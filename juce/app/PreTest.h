// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [pretest] What the first hardware session needs from the app itself (docs/HW_TEST_PLAN.md):
// - the start-up DIAG block (firmware, kernel, cores + governor, glibc, memory, data folder + mounts, sound cards +
//   PCMs, MIDI ports, display, boot-menu session, the short start-up waits) and the thread map (src/threads.h),
// - a crash handler that writes the signal, PC / LR / fault address, the backtrace and the /proc/self/maps lines
//   needed to decode it (addr2line on build/sp16-juce-app.sym with address - mapping start) to both logs,
// - the 5 s frame line (src/frametime.h: paint / present per page) + SoC temperature + CPU clock (read on a
//   monitor thread, never on the audio or UI thread),
// - quit to the boot menu: SHIFT + BACK held 2 s (boot-menu sessions only); if the project changed since it was
//   opened / saved, a stock-style CONFIRM popup first. Nothing is saved on the way out; exit code 0 (the boot menu
//   documents no exit-code contract: "An app quits: the menu comes back"). On 6.12 the session's bootmenu.stay marker
//   first, so the menu waits instead of counting down back to us (BOOT_SPEC decision 34).
#pragma once
#include "../../src/plat/plat_storage.h"        // [plat] the data / internal / stick paths
#include "../../src/plat/plat_board.h"          // [plat] the unit marker, the release file
#include "../../src/plat/plat_display.h"        // [ember16-612] PLAT_DISPLAY_X11
#include "../../src/plat/plat_midi.h"           // [ember16-612] PLAT_MIDI_READY_PATH
#include "../../src/plat/plat_power.h"          // [ember16-612] the 6.12 quit request
#include "UnitMirror.h"                         // [ember16-612] the stock-side copy is joined before a quit
#include <JuceHeader.h>
#include <atomic>
#include <climits>
#include <cmath>
#include <time.h>
#include <csignal>
#include <thread>
#include <execinfo.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <unistd.h>
#ifdef __linux__
#include <gnu/libc-version.h>
#include <sys/prctl.h>
#include <ucontext.h>
#endif
#include "Log.h"
#include "BootMenu.h"
#include "PreTestCore.h"
#include "System.h"
#include "JuceRenderer.h"
extern "C" {
#include "../../src/frametime.h"
#include "../../src/threads.h"
#include "../../src/project.h"
#include "../../src/sp16.h"
}
#include "../../src/plat/plat_audio.h"      // [plat] the sound card ids
#include "../../src/plat/plat_panel.h"      // [plat] the panel / strip device names

namespace pretest
{
// ------------------------------------------------------------------ small readers (root prefix: tests)
inline juce::String readText (const juce::String& path, int maxBytes = 16384)
{
    juce::String s;
    if (FILE* f = std::fopen (path.toRawUTF8(), "r"))
    {
        char buf[1024]; size_t n; int total = 0;
        while (total < maxBytes && (n = std::fread (buf, 1, sizeof buf, f)) > 0) { s += juce::String::fromUTF8 (buf, (int) n); total += (int) n; }
        std::fclose (f);
    }
    return s;
}
inline juce::String firstLine (const juce::String& path) { return readText (path, 512).upToFirstOccurrenceOf ("\n", false, false).trim(); }

// The installed base firmware (the boot menu runs on top of stock: expected 1.60). Stock writes its Version No. to
// /tmp/release.txt (UTILITY > SYSTEM reads it, System.h); our /tmp may be the menu's, so init's is the fallback.
inline juce::String firmwareRaw()
{
    for (auto* p : { PLAT_FW_RELEASE_FILE, "/proc/1/root" PLAT_FW_RELEASE_FILE })
        if (auto r = readText (p, 256).trim(); r.isNotEmpty()) return r;
    return {};
}

// ------------------------------------------------------------------ start-up waits (cheap safety)
// Stock has fully booted before the boot menu starts us (power on -> stock up -> stick seen -> stock stopped -> menu),
// so these normally pass at once. Short timeouts, unit only; each result is one DIAG line.
inline void startupWaits()
{
    const bool unit = sys::onUnit();
    double budget = unit ? 10.0 : 0.0;                    // one shared budget: a wrong guess costs 10 s at most
    auto one = [&budget] (const char* what, std::function<bool()> ready)
    {
        const double w = waitFor (ready, juce::jmin (5.0, budget));
        budget = juce::jmax (0.0, budget - (w < 0 ? -w : w));
        logLine (juce::String ("DIAG wait: ") + what + (w < 0 ? juce::String (" NOT ready after ") + juce::String (-w, 1) + " s, going on"
                                                       : w > 0.05 ? juce::String (" ready after ") + juce::String (w, 1) + " s" : juce::String (" ready")));
    };
    one (PLAT_DATA_DIR " writable", [] { return ::access (PLAT_DATA_DIR, W_OK) == 0; });
    one (PLAT_EMMC_DIR " mounted", [] { return fileHas ("/proc/mounts", " " PLAT_EMMC_DIR " "); });
    one ("sound cards " PLAT_AUDIO_CARD_MAIN " + " PLAT_AUDIO_CARD_AUX, [] { return fileHas ("/proc/asound/cards", PLAT_AUDIO_CARD_MAIN) && fileHas ("/proc/asound/cards", PLAT_AUDIO_CARD_AUX); });   // [plat]
    if (! sys::inEmulator())
        one ("panel + touch strip devices", [] { return ::access (PLAT_PANEL_DEV, F_OK) == 0 && ::access (PLAT_STRIP_DEV, F_OK) == 0; });   // [plat]
    one (PLAT_MIDI_READY_WHAT, [] { return ::access (PLAT_MIDI_READY_PATH, F_OK) == 0; });   // [ember16-612] stock: the sequencer
    if (PLAT_DISPLAY_X11)                                 // [ember16-612] 6.12 has no X server: nothing to wait for
        one ("X display :0 (/tmp/.X11-unix/X0 or abstract)", [] { return ::access ("/tmp/.X11-unix/X0", F_OK) == 0 || fileHas ("/proc/net/unix", "X11-unix/X0"); });
    if (! unit) logLine ("DIAG wait: not on the unit: no waiting, states only");
}

// ------------------------------------------------------------------ DIAG block
// [unitfix] glibc 2.13's double pow / sin / exp (IBM accurate mathlib) have rare multi-precision slow paths; one in an
// audio block would explain the unit's 6-12 ms renders. Times 40000 calls each over audio-like arguments, in batches of
// 8, and logs the worst batch: a slow path shows as a batch far above the average.
inline void libmProbe()
{
    auto now = [] { timespec t; clock_gettime (CLOCK_MONOTONIC, &t); return (double) t.tv_sec + t.tv_nsec * 1e-9; };
    juce::String line ("DIAG libm (worst batch of 8 / average per call, us):");
    volatile double sink = 0.0;
    uint32_t seed = 12345u;
    auto rnd = [&seed] { seed = seed * 1664525u + 1013904223u; return (double) (seed >> 8) / 16777216.0; };
    for (int f = 0; f < 5; ++f)
    {
        double worst = 0.0, total = 0.0;
        for (int b = 0; b < 5000; ++b)
        {
            double a[8];
            for (auto& x : a) x = rnd();
            const double t0 = now();
            for (double x : a)
                sink = sink + (f == 0 ? std::pow (2.0, (x - 0.5) * 4800.0 / 1200.0) : f == 1 ? std::exp2 ((x - 0.5) * 4.0)
                               : f == 2 ? std::sin (6.283185307179586 * x) : f == 3 ? std::exp (-x * 20.0) : std::pow (x * 1.27, 2.9));
            const double dt = now() - t0;
            total += dt; worst = std::max (worst, dt);
        }
        static const char* const kName[5] = { "pow(2,c/1200)", "exp2", "sin", "exp", "pow(x,2.9)" };
        line << " " << kName[f] << " " << juce::String (worst * 1e6, 1) << " / " << juce::String (total * 1e6 / 40000.0, 3);
    }
    logLine (line);
}

inline void diagUsb();                                                          // [lead] below

inline void diagBlock()
{
    libmProbe();                                                              // [unitfix]
    const auto fw = firmwareRaw();
    logLine ("DIAG firmware: " + (fw.isEmpty() ? juce::String (PLAT_FW_RELEASE_FILE " not found (version unknown)")
                                               : fw.replace ("\n", " | ") + (fw.contains ("1.60") ? "" : "  WARNING: not 1.60; the boot-menu base is meant to be stock 1.60")));
    utsname u {};
    ::uname (&u);
    logLine (juce::String ("DIAG kernel: ") + juce::String (u.sysname) + " " + juce::String (u.release) + " " + juce::String (u.version) + " " + juce::String (u.machine));
    {
        juce::String hw;
        for (auto l : juce::StringArray::fromLines (readText ("/proc/cpuinfo")))
            if (l.startsWith ("Hardware") || l.startsWith ("Processor") || (hw.isEmpty() && l.startsWith ("model name")))
                hw << l.fromFirstOccurrenceOf (":", false, false).trim() << "; ";
        logLine ("DIAG cpu: " + juce::String ((int) sysconf (_SC_NPROCESSORS_ONLN)) + " online of " + juce::String ((int) sysconf (_SC_NPROCESSORS_CONF))
                 + ", " + (hw.isEmpty() ? juce::String ("cpuinfo n/a") : hw.dropLastCharacters (2)));
    }
    threads_log_system();
#ifdef __linux__
    logLine (juce::String ("DIAG libc: glibc ") + gnu_get_libc_version() + ", " + juce::SystemStats::getJUCEVersion());
#else
    logLine ("DIAG libc: (not Linux), " + juce::SystemStats::getJUCEVersion());
#endif
    {
        juce::String m;
        for (auto l : juce::StringArray::fromLines (readText ("/proc/meminfo")))
            if (l.startsWith ("MemTotal") || l.startsWith ("MemFree") || l.startsWith ("Cached") || l.startsWith ("SwapTotal"))
                m << l.replace (" ", "") << " ";
        for (auto l : juce::StringArray::fromLines (readText ("/proc/self/status")))
            if (l.startsWith ("VmRSS") || l.startsWith ("VmLck")) m << l.replace (" ", "").replace ("\t", "") << " ";
        logLine ("DIAG memory: " + (m.isEmpty() ? juce::String ("n/a") : m.trim()));
    }
    {
        struct statvfs v {};
        const bool st = ::statvfs (PLAT_DATA_DIR, &v) == 0;
        juce::String files;
        for (auto* f : { "Toraiz_SP16.dat", "padcalibration.xml", "touchcalibration.xml", "userTouchCalibration.xml" })
        {
            unitdata::Source s;
            unitdata::path (f, &s);
            files << f << " = " << unitdata::sourceName (s) << ", ";
        }
        logLine ("DIAG data: " PLAT_DATA_DIR " " + juce::String (::access (PLAT_DATA_DIR, W_OK) == 0 ? "writable" : "NOT writable")
                 + (st ? ", free " + juce::String ((double) v.f_bavail * (double) v.f_bsize / 1048576.0, 1) + " MB" : juce::String())
                 + "; " + files.dropLastCharacters (2) + (unitdata::session() ? "" : " (fallback to the unit's files only in a boot-menu session)"));
        juce::String mounts;
        for (auto l : juce::StringArray::fromLines (readText ("/proc/mounts")))
        {
            const auto mp = l.fromFirstOccurrenceOf (" ", false, false).upToFirstOccurrenceOf (" ", false, false);
            if (mp == "/" || mp == PLAT_DATA_DIR || mp == PLAT_EMMC_DIR || mp.startsWith (PLAT_MEDIA_DIR "usb") || mp == "/tmp" || mp == "/root")
                mounts << l.upToLastOccurrenceOf (" ", false, false).upToLastOccurrenceOf (" ", false, false) << " | ";
        }
        logLine ("DIAG mounts: " + (mounts.isEmpty() ? juce::String ("n/a") : mounts.dropLastCharacters (3)) + "; namespace "
                 + (bootmenu::ownMounts() > 0 ? "own" : bootmenu::ownMounts() == 0 ? "shared with init" : "unknown"));
    }
    {
        juce::String cards, pcms, midi;
        for (auto l : juce::StringArray::fromLines (readText ("/proc/asound/cards"))) if (l.contains ("[")) cards << l.trim() << " | ";
        for (auto l : juce::StringArray::fromLines (readText ("/proc/asound/pcm"))) if (l.isNotEmpty()) pcms << l.trim() << " | ";
        for (auto l : juce::StringArray::fromLines (readText ("/proc/asound/seq/clients"))) if (l.startsWith ("Client")) midi << l.trim() << " | ";
        juce::String raw;
        for (auto& f : juce::File ("/dev/snd").findChildFiles (juce::File::findFiles, false, "midiC*")) raw << f.getFileName() << " ";
        logLine ("DIAG sound cards: " + (cards.isEmpty() ? juce::String ("none") : cards.dropLastCharacters (3)));
        logLine ("DIAG pcms: " + (pcms.isEmpty() ? juce::String ("none") : pcms.dropLastCharacters (3)));
        logLine ("DIAG midi: rawmidi " + (raw.isEmpty() ? juce::String ("none") : raw.trim()) + "; sequencer clients "
                 + (midi.isEmpty() ? juce::String ("n/a") : midi.dropLastCharacters (3)));
    }
    diagUsb();                                                                  // [lead] USB-B audio research (2026-11-29)
}

// [lead] user 2026-11-29 (outputs / USB-B as an audio interface): read-only facts about the unit's USB, logged once at
// start: the gadget modules shipped (is there a USB audio gadget, g_audio2.ko, and what parameters does it take), what is
// loaded, the device controller, the kernel's USB / UAC options, and USB-A host devices. Nothing is loaded or switched.
inline void diagUsb()
{
    utsname u {};
    ::uname (&u);
    const juce::File modDir (juce::String ("/lib/modules/") + juce::String (u.release));
    juce::String mods, audioInfo;
    for (auto& f : modDir.findChildFiles (juce::File::findFiles, true, "*.ko"))
    {
        const auto n = f.getFileName();
        if (! (n.startsWith ("g_") || n.containsIgnoreCase ("gadget") || n.containsIgnoreCase ("udc") || n.containsIgnoreCase ("s1r")
               || n.containsIgnoreCase ("usb") || n.containsIgnoreCase ("audio") || n.containsIgnoreCase ("midi"))) continue;
        mods << n << " (" << juce::String (f.getSize()) << " B) ";
        if (n.startsWith ("g_audio") || n.containsIgnoreCase ("uac"))
        {   // modinfo strings live in the .ko as NUL-separated "key=value": keep description / parm / alias / depends
            juce::MemoryBlock mb;
            if (f.getSize() < 2 * 1024 * 1024 && f.loadFileAsData (mb))
            {
                const char* p = (const char*) mb.getData();
                const size_t len = mb.getSize();
                for (size_t i = 0; i < len; )
                {
                    size_t j = i;
                    while (j < len && p[j] >= 32 && p[j] < 127) ++j;
                    if (j - i >= 6)
                    {
                        const juce::String s (p + i, j - i);
                        if (s.startsWith ("description=") || s.startsWith ("parm=") || s.startsWith ("depends=") || s.startsWith ("alias=")
                            || s.startsWith ("vermagic=") || s.containsIgnoreCase ("UAC") || s.containsIgnoreCase ("p_chmask")
                            || s.containsIgnoreCase ("c_chmask") || s.containsIgnoreCase ("srate"))
                            audioInfo << n << ": " << s << " | ";
                    }
                    i = j + 1;
                }
            }
        }
    }
    logLine ("DIAG usb modules (" + modDir.getFullPathName() + "): " + (mods.isEmpty() ? juce::String ("none found") : mods.trim()));
    if (audioInfo.isNotEmpty()) logLine ("DIAG usb audio gadget: " + audioInfo.dropLastCharacters (3).substring (0, 1500));
    juce::String loaded;
    for (auto l : juce::StringArray::fromLines (readText ("/proc/modules"))) if (l.isNotEmpty()) loaded << l.upToFirstOccurrenceOf (" ", false, false) << " ";
    juce::String udc;
    for (auto& f : juce::File ("/sys/class/udc").findChildFiles (juce::File::findDirectories | juce::File::findFiles, false)) udc << f.getFileName() << " ";
    logLine ("DIAG usb loaded modules: " + (loaded.isEmpty() ? juce::String ("none") : loaded.trim()) + "; udc: " + (udc.isEmpty() ? juce::String ("none") : udc.trim()));
    {   // kernel options: /proc/config.gz (gzip) when the kernel exposes it
        juce::String opts;
        juce::File cfg ("/proc/config.gz");
        if (cfg.existsAsFile())
        {
            juce::MemoryBlock raw;                              // /proc files report size 0: read to EOF by hand
            if (std::FILE* fp = std::fopen ("/proc/config.gz", "rb"))
            {
                char buf[8192];
                size_t n;
                while ((n = std::fread (buf, 1, sizeof buf, fp)) > 0 && raw.getSize() < 4 * 1024 * 1024) raw.append (buf, n);
                std::fclose (fp);
            }
            if (raw.getSize() > 0)
            {
                juce::MemoryInputStream min (raw, false);
                juce::GZIPDecompressorInputStream gz (&min, false, juce::GZIPDecompressorInputStream::gzipFormat);
                const auto text = gz.readEntireStreamAsString();
                for (auto l : juce::StringArray::fromLines (text))
                    if ((l.contains ("USB_GADGET") || l.contains ("USB_AUDIO") || l.contains ("SND_USB") || l.contains ("USB_MIDI")
                         || l.contains ("USB_G_") || l.contains ("USB_F_") || l.contains ("USB_EHCI") || l.contains ("USB_CONFIGFS"))
                        && ! l.startsWith ("# CONFIG_") ) opts << l.fromFirstOccurrenceOf ("CONFIG_", false, false) << " ";
            }
        }
        logLine ("DIAG usb kernel options: " + (opts.isEmpty() ? juce::String (cfg.existsAsFile() ? "none of interest" : "/proc/config.gz absent") : opts.trim()));
    }
    {   // USB host side (USB-A): every device's vendor:product and name
        juce::String devs;
        for (auto& d : juce::File ("/sys/bus/usb/devices").findChildFiles (juce::File::findDirectories, false))
        {
            const auto vid = firstLine (d.getFullPathName() + "/idVendor"), pid = firstLine (d.getFullPathName() + "/idProduct");
            if (vid.isEmpty()) continue;
            devs << d.getFileName() << " " << vid << ":" << pid << " " << firstLine (d.getFullPathName() + "/product") << " (class "
                 << firstLine (d.getFullPathName() + "/bDeviceClass") << ", " << firstLine (d.getFullPathName() + "/speed") << " Mb/s) | ";
        }
        logLine ("DIAG usb host devices: " + (devs.isEmpty() ? juce::String ("none") : devs.dropLastCharacters (3)));
    }
    {
        const char* d = std::getenv ("DISPLAY");
        logLine (juce::String ("DIAG display: DISPLAY ") + (d != nullptr ? d : "(unset: JUCE uses :0.0)") + ", X socket "
                 + (::access ("/tmp/.X11-unix/X0", F_OK) == 0 ? "/tmp/.X11-unix/X0" : "MISSING") + ", fb0 "
                 + firstLine ("/sys/class/graphics/fb0/virtual_size") + " " + firstLine ("/sys/class/graphics/fb0/bits_per_pixel") + " bpp, draw path cpu (JUCE software)");
    }
    logLine (juce::String ("DIAG session: ") + (bootmenu::active() ? "boot menu (stick " + juce::String (bootmenu::env ("BOOTMENU_STICK")) + ", app " + juce::String (bootmenu::appId()) + ")"
                                                                   : juce::String ("not a boot-menu session"))
             + (sys::inEmulator() ? ", emulator" : sys::onUnit() ? ", unit" : ", other host"));
}
// after the window exists: what JUCE sees
inline void diagDisplay()
{
    if (auto* m = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
        logLine ("DIAG display: JUCE primary " + m->totalArea.toString() + " scale " + juce::String (m->scale, 2) + " refresh "
                 + (m->verticalFrequencyHz ? juce::String (*m->verticalFrequencyHz, 1) + " Hz" : juce::String ("n/a (JUCE paints at 100 Hz)")));
    else logLine ("DIAG display: JUCE sees no display");
}

// ------------------------------------------------------------------ crash handler
struct Crash
{
    static char* exe() { static char e[256]; return e; }
    static void write (const char* s, size_t n) { bootmenu::StickLog::crashWrite (s, n); }
    static void line (const char* s) { write (s, std::strlen (s)); }
    static void (*&beforeReport())() { static void (*f)() = nullptr; return f; }   // [gpu] runs first (screen restore)

    static void handler (int sig, siginfo_t* si, void* uc)
    {
        if (beforeReport() != nullptr) beforeReport()();                         // [gpu]
        static char maps[65536];
        char msg[192];
        unsigned long addr[34];
        int na = 0;
        char tname[17] = "?";
#ifdef __linux__
        prctl (PR_GET_NAME, tname, 0, 0, 0);
#endif
        int n = std::snprintf (msg, sizeof msg, "[sp16-mod] app: crash signal %d (%s) in thread '%s' fault address %p\n", sig,
                               sig == SIGSEGV ? "SIGSEGV" : sig == SIGBUS ? "SIGBUS" : sig == SIGILL ? "SIGILL" : sig == SIGFPE ? "SIGFPE" : sig == SIGABRT ? "SIGABRT" : "?",
                               tname, si != nullptr ? si->si_addr : nullptr);
        write (msg, (size_t) n);
#if defined(__linux__) && defined(__arm__)
        if (uc != nullptr)
        {
            const auto& mc = static_cast<ucontext_t*> (uc)->uc_mcontext;
            n = std::snprintf (msg, sizeof msg, "[sp16-mod] app:   pc %08lx lr %08lx sp %08lx\n", (unsigned long) mc.arm_pc, (unsigned long) mc.arm_lr, (unsigned long) mc.arm_sp);
            write (msg, (size_t) n);
            addr[na++] = (unsigned long) mc.arm_pc; addr[na++] = (unsigned long) mc.arm_lr;
        }
#else
        (void) uc;
#endif
        void* bt[32];
        const int k = backtrace (bt, 32);
        for (int i = 0; i < k; ++i)
        {
            n = std::snprintf (msg, sizeof msg, "[sp16-mod] app:   at %p\n", bt[i]);
            write (msg, (size_t) n);
            if (na < 34) addr[na++] = (unsigned long) bt[i];
        }
        // the mappings that decode them: addr2line -e build/sp16-juce-app.sym (address - start + offset)
        const int fd = ::open ("/proc/self/maps", O_RDONLY);
        size_t len = 0;
        if (fd >= 0) { ssize_t r; while (len < sizeof maps && (r = ::read (fd, maps + len, sizeof maps - len)) > 0) len += (size_t) r; ::close (fd); }
        line ("[sp16-mod] app:   maps (decode: addr2line -f -e build/sp16-juce-app.sym 0x<address - start + offset>):\n");
        const int m = mapsLinesFor (maps, len, addr, na, exe(), [] (const char* s, size_t l)
        {
            write ("[sp16-mod] app:   map ", 22); write (s, l); write ("\n", 1);
        });
        n = std::snprintf (msg, sizeof msg, "[sp16-mod] app:   maps: %d bytes read%s, %d lines matched, exe %s\n", (int) len, fd < 0 ? " (unreadable)" : "", m, exe());
        write (msg, (size_t) n);
        _exit (128 + sig);
    }

    static void install()
    {
        (void) ::readlink ("/proc/self/exe", exe(), 255);
        void* warm[2]; (void) backtrace (warm, 2);          // loads libgcc's unwinder now, not inside the handler
        static char alt[65536];                              // the main thread's stack overflow still reports
        stack_t ss {}; ss.ss_sp = alt; ss.ss_size = sizeof alt;
        (void) sigaltstack (&ss, nullptr);
        struct sigaction sa {};
        sa.sa_sigaction = &handler;
        sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND;
        sigemptyset (&sa.sa_mask);
        for (int sig : { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT }) sigaction (sig, &sa, nullptr);
    }
};

// ------------------------------------------------------------------ monitor thread: SoC temperature, CPU clock
class Sensors
{
public:
    void start()
    {
        for (int i = 0; i < 4; ++i)
        {
            const auto base = "/sys/class/thermal/thermal_zone" + juce::String (i);
            if (::access ((base + "/temp").toRawUTF8(), R_OK) == 0) { zones.add (base + "/temp"); names.add (firstLine (base + "/type")); }
        }
        if (zones.isEmpty())
            for (int i = 0; i < 4; ++i)
                if (auto p = "/sys/class/hwmon/hwmon" + juce::String (i) + "/temp1_input"; ::access (p.toRawUTF8(), R_OK) == 0) { zones.add (p); names.add ("hwmon" + juce::String (i)); }
        logLine ("DIAG temperature: " + (zones.isEmpty() ? juce::String ("no thermal_zone / hwmon sensor: temperature n/a") : zones.joinIntoString (", ")));
        // [unitfix] the thread runs even without sensors: it also hosts the spin watchdog (threads_watchdog)
        run = true;
        th = std::thread ([this]
        {
            thread_role ("monitor");
            while (run.load())
            {
                for (int i = 0; i < juce::jmin (3, zones.size()); ++i)
                {
                    const double c = parseTemp (firstLine (zones[i]).toRawUTF8());
                    tenths[i].store (c < -999.0 ? INT32_MIN : (int) std::lround (c * 10.0));
                }
                freq.store (firstLine ("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq").getIntValue());
                threads_mlock_new();                                              // [unitfix3] lock what was allocated since
                for (int k = 0; k < 50 && run.load(); ++k)
                {
                    juce::Thread::sleep (100);
                    if (k % 10 == 9) threads_watchdog();                          // [unitfix] demote a spinning FIFO thread
                }
            }
        });
    }
    void stop() { run = false; if (th.joinable()) th.join(); }
    ~Sensors() { stop(); }
    juce::String text() const
    {
        juce::String s;
        for (int i = 0; i < juce::jmin (3, zones.size()); ++i)
        {
            const int t = tenths[i].load();
            s << (i ? ", " : "") << names[i] << " " << (t == INT32_MIN ? juce::String ("n/a") : juce::String (t / 10.0, 1) + " C");
        }
        if (s.isEmpty()) s = "temp n/a";
        if (const int f = freq.load(); f > 0) s << ", cpu0 " << juce::String (f / 1000) << " MHz";
        return s;
    }
private:
    static bool haveFreq() { return ::access ("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq", R_OK) == 0; }
    juce::StringArray zones, names;
    std::atomic<int> tenths[3] { { INT32_MIN }, { INT32_MIN }, { INT32_MIN } };
    std::atomic<int> freq { 0 };
    std::atomic<bool> run { false };
    std::thread th;
};

// ------------------------------------------------------------------ UI-thread monitor: the 5 s line
class Monitor
{
public:
    Sensors sensors;
    void tick (double now)
    {
        char buf[1024];
        if (ft_report (now, buf, sizeof buf)) logLine (juce::String (buf) + " | " + sensors.text()
                                                       + " | reopens main " + juce::String ((juce::int64) audio_reopens (0)) + " phones " + juce::String ((juce::int64) audio_reopens (1))
                                                       + " loop " + juce::String ((juce::int64) audio_reopens (2)) + " capture " + juce::String ((juce::int64) audio_reopens (3)));
        if (! dumped && now - start > 10.0) { dumped = true; threads_dump ("10 s"); logLine ("DIAG memory at 10 s: " + vm()); }
#ifdef SP16_TEST_CRASH_AT
        if (now - start > SP16_TEST_CRASH_AT) crashNow();
#endif
    }
    void begin (double now) { start = now; }
    // test builds only (SP16_TEST_CRASH_AT / SP16_TEST_CRASH_KEY = SHIFT + HOME): exercise the crash report
    static void crashNow() { logLine ("TEST BUILD: crashing on purpose"); *(volatile int*) nullptr = 1; }
    static juce::String vm()
    {
        juce::String m;
        for (auto l : juce::StringArray::fromLines (readText ("/proc/self/status")))
            if (l.startsWith ("VmRSS") || l.startsWith ("VmLck") || l.startsWith ("Threads")) m << l.replace (" ", "").replace ("\t", "") << " ";
        return m.isEmpty() ? juce::String ("n/a") : m.trim();
    }
private:
    double start = 0.0;
    bool dumped = false;
};

// ------------------------------------------------------------------ quit to the boot menu
class Quit
{
public:
    enum Act { None, Swallow, QuitNow };
    bool shown() const { return open; }                              // [uipolish] the shell hides overlays under it
    // every panel poll: SHIFT / BACK state; `modified` asked only when the hold fires. Swallow = the shell drops the
    // buttons of this frame (the hold, and everything while the popup is up).
    Act poll (bool shift, bool back, double now, const std::function<bool()>& modified, const std::function<bool()>& busy)
    {
        if (waitingIo) { if (busy()) return Swallow; waitingIo = false; return decide (modified); }
        if (open)
        {
            if (back && ! backWas) { close(); logLine ("quit: cancelled (BACK)"); }
            backWas = back;
            return Swallow;
        }
        // [lead] user 2026-11-29: the unit logs had no quit line at all (quick taps): log when the combo starts and how
        // long it was held when released early
        const bool both = shift && back;
        if (both && ! bothWas) { bothAt = now; logLine ("quit: SHIFT + BACK down, hold " + juce::String (QuitHold::kHold, 1) + " s to quit"); }
        if (! both && bothWas && hold.holding()) logLine ("quit: SHIFT + BACK released after " + juce::String (now - bothAt, 2) + " s (not quitting)");
        bothWas = both;
        const bool fired = hold.feed (shift, back, now);
        if (! fired) return None;
#ifndef SP16_TEST_QUIT_ANYWHERE                        // test builds: the emulator runs ours as the installed app
        if (! bootmenu::active()) { logLine ("quit: SHIFT + BACK held 2 s: ignored (not a boot-menu session: nothing to return to)"); return Swallow; }
#endif
        if (busy()) { logLine ("quit: waiting for project / sampling I/O"); waitingIo = true; return Swallow; }
        return decide (modified);
    }
    bool isOpen() const { return open; }
    void paint (JuceRenderer& r, juce::Graphics& g) { if (open) r.run (g, [this] (emit_fn e, void* c) { popup_walk (&pop, e, c); }); }
    // a touch while the popup is up: 1 = CANCEL, 2 = OK (quit), 0 = elsewhere
    int touch (int x, int y)
    {
        char key[96];
        if (! open || ! popup_hit (&pop, x, y, key, sizeof key)) return 0;
        if (! std::strcmp (key, "bt_1_p0001_genbtn")) { close(); logLine ("quit: cancelled"); return 1; }
        if (! std::strcmp (key, "bt_2_p0001_genbtn")) { close(); logLine ("quit: OK, quitting without saving"); return 2; }
        return 0;
    }
    std::function<void()> repaint;
    static void quitApp()
    {
        logLine ("quit: back to the boot menu (exit code 0, nothing saved)");
        unitmirror::stopAndJoin();                       // [ember16-612] no copy left writing to the data folder
        if (plat_power_stay_mark() != 0) logLine ("quit: could not write bootmenu.stay (the menu counts down instead of waiting)");   // [staymenu]
        if (plat_power_quit_request ("menu") != 0) logLine ("quit: could not write " PLAT_NEXT_REQUEST " (the 6.12 init shows the menu anyway)");   // [ember16-612]
        juce::JUCEApplicationBase::getInstance()->setApplicationReturnValue (0);
        juce::JUCEApplicationBase::quit();
    }
private:
    QuitHold hold;
    popup_t pop {};
    bool open = false, backWas = true, waitingIo = false, bothWas = false;   // [lead] bothWas / bothAt: hold log
    double bothAt = 0.0;
    Act decide (const std::function<bool()>& modified)
    {
        if (! modified()) { logLine ("quit: SHIFT + BACK held 2 s, project unchanged"); return QuitNow; }
        std::memset (&pop, 0, sizeof pop);
        pop.kind = POP_CONFIRM; pop.title = "QUIT TO BOOT MENU";
        pop.lines[0] = "The project has unsaved changes."; pop.lines[1] = "Quit without saving?";
        pop.buttons[0] = "CANCEL"; pop.buttons[1] = "OK";
        open = true; backWas = true;
        logLine ("quit: SHIFT + BACK held 2 s, project changed: asking");
        if (repaint) repaint();
        return Swallow;
    }
    void close() { open = false; pop.kind = POP_NONE; if (repaint) repaint(); }
};
} // namespace pretest
