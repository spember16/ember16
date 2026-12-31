// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [bootmenu] Running as an app of the community boot menu (github.com/freesp16/bootmenu v1.1.0, a separate GPL program
// we are only started by; none of its code is used here). Plain POSIX C++, no JUCE (Mac test: tools/bootmenu_test.sh).
//
// What the boot menu gives us, compared with the stock start-up (/etc/rc.d/rc.local -> /root/pdj/apl_start ->
// /root/pdj/EP085_Main_R &, read from the 1.60 rootfs):
// - The unit has booted stock fully first: apl_start mounted /root/data (ubifs) and /mnt/emmc (usb_gadget.sh), set
//   the IRQ / thread affinities and sched_rt_runtime_us=-1, loaded snd-din-midi + midi_thru; X (Xfbdev :0) runs. The
//   menu then stops the official app and starts ours (as root) with the panel, the strip and the audio free.
// - stdout / stderr are appended straight to <stick>/bootmenu.log (a FAT file); stock's go nowhere.
// - The binary is a RAM copy (/tmp/bootmenu/run/<id>.bin, run_from=ram); cwd = the app folder on the stick.
// - /root/data = <stick>/<id>-data/ (bind mount; v1.1.0 on the unit logs "/root/data redirect: global" = in init's
//   namespace, shared with the unit [usbms]; a private `unshare -m` one is also possible), so stock's
//   Toraiz_SP16.dat, padcalibration.xml, touchcalibration.xml and userTouchCalibration.xml are not there (defaults).
// - BOOTMENU_STICK / _APP_DIR / _APP_ID / _UNIT set; HOME = the data folder; DISPLAY=:0 exported (JUCE falls back to
//   :0.0 anyway, as under apl_start, which never exports it).
// - Pulling the stick: SIGTERM, 3 s, SIGKILL, then the official app is started again.
// This file: the session facts, our own capped log on the stick (a tee of fd 2), and the USB MASS STORAGE rule.
#pragma once
#include "../../src/plat/plat_storage.h"        // [plat] the data / internal / stick paths
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

namespace bootmenu
{
inline void syncFd (int fd)
{
#ifdef __APPLE__
    ::fsync (fd);                                          // the Mac test (macOS has no public fdatasync)
#else
    ::fdatasync (fd);
#endif
}
inline const char* env (const char* k) { const char* v = std::getenv (k); return v != nullptr && *v ? v : nullptr; }
inline bool active() { return env ("BOOTMENU_STICK") != nullptr; }
inline std::string appId() { const char* v = env ("BOOTMENU_APP_ID"); return v != nullptr ? v : "sp16app"; }
// [sp16boot] The boot menu may also run from the unit's own eMMC (a folder such as /mnt/emmc/sp16boot, started at power-on
// by the internal launcher's start-up hook): its "stick" is then that folder, not a USB stick. A real stick plugged in
// later is still /media/usb1/sda1 (projects, samples), and pulling it does not end the session.
inline bool sessionOnStick (const char* stick) { return stick != nullptr && std::strncmp (stick, PLAT_MEDIA_DIR, sizeof PLAT_MEDIA_DIR - 1) == 0; }
inline bool sessionOnEmmc (const char* stick) { return stick != nullptr && std::strncmp (stick, PLAT_EMMC_DIR "/", sizeof (PLAT_EMMC_DIR "/") - 1) == 0; }
inline bool onStick() { return sessionOnStick (env ("BOOTMENU_STICK")); }

// [usbstop] Ember16 boot's runner and its stick watcher keep the session log (<stick>/bootmenu.log) open for writing,
// and a stick with a file open for writing cannot be made read-only: USB STOP always said "still in use" (user report
// 2026-12-16). Runners that know it (runner.caps "release-log") move that log to RAM when release_log appears and
// answer with log_moved (the runner) and log_moved.watch (the watcher, when there is one). Only asked when the log is
// on one of `dirs`. 1 = released (or nothing to release), 0 = no answer within waitMs, -1 = an older runner.
inline int releaseRunnerLog (const std::vector<std::string>& dirs, int waitMs = 3000, const char* base = "/tmp/bootmenu")
{
    auto readLine = [] (const std::string& path) {
        std::string l;
        if (FILE* f = std::fopen (path.c_str(), "r")) { char b[512]; if (std::fgets (b, sizeof b, f) != nullptr) l = b; std::fclose (f); }
        while (! l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
        return l;
    };
    auto exists = [] (const std::string& path) { struct stat st {}; return ::stat (path.c_str(), &st) == 0; };
    const std::string b (base), log = readLine (b + "/log.path");
    bool there = false;
    for (auto& d : dirs) there = there || (! log.empty() && log.rfind (d + "/", 0) == 0);
    if (! there) return 1;
    if (readLine (b + "/runner.caps").find ("release-log") == std::string::npos) return -1;
    if (FILE* f = std::fopen ((b + "/release_log").c_str(), "w")) std::fclose (f);
    const std::string w = readLine (b + "/watcher.pid");
    const bool watcher = ! w.empty() && ::kill (std::atoi (w.c_str()), 0) == 0;
    for (int t = 0; t <= waitMs; t += 50)
    {
        if (exists (b + "/log_moved") && (! watcher || exists (b + "/log_moved.watch"))) return 1;
        ::usleep (50 * 1000);
    }
    return 0;
}
inline bool onEmmc() { return sessionOnEmmc (env ("BOOTMENU_STICK")); }
// The one-line note about the session's "stick" at start ("" = nothing to say)
inline std::string stickNote (const char* stick)
{
    if (stick == nullptr) return "";
    if (std::strcmp (stick, PLAT_STICK_DIR) == 0) return "";
    if (sessionOnEmmc (stick))
        return std::string ("boot menu: running from the internal eMMC (") + stick + "); USB projects ($Ext0) stay on " PLAT_STICK_DIR " when a stick is in";
    return std::string ("boot menu: WARNING the stick is not " PLAT_STICK_DIR ": USB projects ($Ext0) are looked for there");
}

// Our log on the stick: <stick>/<id>-data/sp16app.log (the app's own data folder, beside our settings; the menu's
// bootmenu.log keeps getting everything too).
inline std::string logPath (const char* stick, const std::string& id) { return std::string (stick) + "/" + id + "-data/sp16app.log"; }
#if ! SP16_PLAT_STOCK
// [log-612] The 6.12 init (newkernel sp16-app-init.sh) starts us with BOOTMENU_APP_ID = the app folder's name
// (sp16app612) and HOME = the data folder from app.ini (data=sp16app-data), so <stick>/<id>-data is NOT our data
// folder there: the log went to a folder of its own (<session>/sp16app612-data/sp16app.log). On 6.12 the log is
// $HOME/sp16app.log, the same file the stock runs append to (HOME is rebased to the stock path by plat_storage_prepare).
inline std::string logPath612 (const char* stick, const std::string& id)
{
    const char* home = env ("HOME");
    struct stat st {};
    if (home != nullptr && home[0] == '/' && ::stat (home, &st) == 0 && S_ISDIR (st.st_mode)) return std::string (home) + "/sp16app.log";
    return logPath (stick, id);
}
#endif

// "is it mounted" over one mounts table (/proc/mounts, /proc/1/mounts)
inline bool listed (const char* table, const char* mountPoint)
{
    bool found = false;
    char want[256];
    std::snprintf (want, sizeof want, " %s ", mountPoint);
    if (FILE* f = std::fopen (table, "r"))
    {
        char line[512];
        while (! found && std::fgets (line, sizeof line, f)) found = std::strstr (line, want) != nullptr;
        std::fclose (f);
    }
    return found;
}
// The whole text of a /proc mounts table ("" when unreadable; /proc files report size 0, so read until EOF)
inline bool readTable (const char* path, std::string& out)
{
    out.clear();
    FILE* f = std::fopen (path, "r");
    if (f == nullptr) return false;
    char buf[1024];
    size_t n;
    while ((n = std::fread (buf, 1, sizeof buf, f)) > 0) out.append (buf, n);
    std::fclose (f);
    return true;
}
// Our mounts are not init's: the menu's `unshare -m` (its bind of /root/data is then only in ours). The unit's kernel
// is 3.0.101, which has no /proc/<pid>/ns/mnt (3.8+), so the two mount tables are compared instead.
// 1 = own namespace, 0 = shared, -1 = a table could not be read.
inline int ownMounts (const char* self = "/proc/self/mounts", const char* init = "/proc/1/mounts")
{
    std::string a, b;
    if (! readTable (self, a) || ! readTable (init, b)) return -1;
    return a != b ? 1 : 0;
}
// [usbms] USB MASS STORAGE MODE: REFUSED on the real unit (boot-menu session or not; only the emulator, where the
// commands are logged and not run, keeps stock's flow). Unit 2026-11-29: the menu's "/root/data redirect: global"
// gave a SHARED namespace, the old own-namespace-only guard let the row through, our "sync; umount /mnt/emmc" really
// unmounted the unit's FAT and "usb_gadget.sh mass_storage probe" never returned (the UI thread stopped; the audio
// thread logged ~30 s more; power-cycle). Nothing ties the hang to the menu: a telnet run would do the same. In an
// own namespace it would also export a FAT init still has mounted. Stock brackets the script with an app call we have
// the USB MIDI port that the script's "modprobe -r g_midi2" needs). Until that is matched and tested: use stock's mode.
enum class MassStorage { allowed, refusedShared, refusedOwn, refusedUnknown, refusedUnit };
inline MassStorage massStorageRule (bool menuSession, bool realUnit,
                                    const char* self = "/proc/self/mounts", const char* init = "/proc/1/mounts")
{
    if (menuSession)
    {
        const int own = ownMounts (self, init);
        return own < 0 ? MassStorage::refusedUnknown : own == 1 ? MassStorage::refusedOwn : MassStorage::refusedShared;
    }
    return realUnit ? MassStorage::refusedUnit : MassStorage::allowed;
}
inline const char* massStorageWhy (MassStorage m)
{
    switch (m)
    {
        case MassStorage::allowed:        return "allowed";
        case MassStorage::refusedShared:  return "boot menu session (mounts shared with the unit): not safe yet, use stock's";
        case MassStorage::refusedOwn:     return "boot menu session (own mount namespace: the unit keeps " PLAT_EMMC_DIR " mounted)";
        case MassStorage::refusedUnknown: return "boot menu session (mount tables unreadable)";
        case MassStorage::refusedUnit:    return "on the unit (not a boot menu session): not safe yet, use stock's";
    }
    return "?";
}

// The rule for the automatic TOUCH PANEL CALIBRATION at start (user decision 2026-11-27): neither our calibration nor
// stock's user calibration exists, and touches come from the real panel (the emulator sends X pointer events, which
// the calibration screen ignores as stock does, so it never opens there).
inline bool autoCalibration (bool oursExists, bool stockUserExists, bool hardwareTouch)
{
    return ! oursExists && ! stockUserExists && hardwareTouch;
}

// A tee of fd 2: everything written to stderr (our "[sp16-mod]" lines from C and C++, JUCE's own) goes on to the old
// fd 2 (bootmenu.log) and into our file, capped at `cap` bytes with `keep` rotations (<file>.1 newest .. <file>.<keep>;
// [xrunlog] was one: a long session's start, where the 2026-12-21 xruns were, had rotated away. The app keeps 3 x 1 MB
// = at most 4 MB with the live file: the unit's eMMC had 494 MB free). The writes happen on this
// thread only (never the audio thread, never the message thread); a write to fd 2 is a pipe write.
// [drivesafety] The lines are gathered in RAM and written + synced in one go every kFlushSec (it was every 2 s, all day
// long, song or not: 43,000 writes of a stick a day, each a moment where a pull or a power cut can hurt its file table).
// At once when kBuf is full, at stop() and in a crash (crashWrite writes what is gathered first). So a pulled stick or a
// freeze loses the last kFlushSec of the log at most. A failing file is closed for good.
class StickLog
{
public:
    static StickLog& get() { static StickLog l; return l; }
    static constexpr int kFlushSec = 20;
    static constexpr size_t kBuf = 64 * 1024;
    std::atomic<bool> away { false };                                    // [stickback] the stick is out: lines wait in RAM (the first 64 KB), the file is opened again when it is back
    std::atomic<int> flushSec { kFlushSec };                             // tests: shorter

    bool start (const std::string& path, size_t capBytes, int keepFiles = 1)
    {
        if (running.load()) return true;
        stopping = false; pumpDone = false;                             // [powerdown] a restart after stop()
        file = path; cap = capBytes; keep = keepFiles < 1 ? 1 : keepFiles > 9 ? 9 : keepFiles;
        const auto slash = file.rfind ('/');
        if (slash != std::string::npos) ::mkdir (file.substr (0, slash).c_str(), 0777);   // usually made by the menu
        if (! openFile()) return false;
        int p[2];
        if (::pipe (p) != 0) { ::close (fd); fd = -1; return false; }
        ::fcntl (p[0], F_SETFD, FD_CLOEXEC);
        out = ::dup (2);
        if (out < 0 || ::dup2 (p[1], 2) < 0) { ::close (p[0]); ::close (p[1]); ::close (fd); fd = -1; return false; }
        ::fcntl (out, F_SETFD, FD_CLOEXEC);
        ::close (p[1]);
        in = p[0];
        crashFd.store (fd); crashOut.store (out);
        running = true;
        std::thread ([this] { pump(); }).detach();
        return true;
    }
    // async-signal-safe: the crash handler's lines go straight to both, past the pipe (the pump dies with us)
    static void crashWrite (const char* s, size_t n)
    {
        const int a = get().crashOut.load(), b = get().crashFd.load();
        if (a < 0) { (void) ::write (2, s, n); return; }
        (void) ::write (a, s, n);
        if (b >= 0)
        {
            const size_t g = get().held.exchange (0);                    // what the pump had not written yet comes first
            if (g > 0 && g <= kBuf) (void) ::write (b, get().hold, g);
            (void) ::write (b, s, n); syncFd (b);
        }
    }
    size_t written() const { return size; }
    bool isRunning() const { return running.load(); }
    // [grainpower] stop the tee for good: fd 2 leaves the pipe (the pipe's last write end goes, so the pump reads what
    // is left, then EOF), the pump writes it out, syncs and closes our file; after this nothing of ours writes there.
    // toNull (standby): fd 2 (+ fd 1 when alsoStdout) and the menu's log fd go to /dev/null, so no file on the stick
    // stays open for writing (the stick is remounted read-only next); else (quit to the menu) fd 2 goes back to the
    // menu's log. Waits up to waitMs for the pump; true = it finished (file synced and closed).
    bool stop (bool toNull, bool alsoStdout = false, int waitMs = 1500)
    {
        if (! running.load()) return false;
        crashFd.store (-1); crashOut.store (-1);                        // the crash handler: plain fd 2 from now on
        const int target = toNull ? ::open ("/dev/null", O_WRONLY | O_CLOEXEC) : out;
        if (target >= 0) { ::dup2 (target, 2); if (alsoStdout) ::dup2 (target, 1); }
        if (toNull && target >= 0) ::close (target);
        stopping = true;                                                // after fd 2 left the pipe: the pump may close it
        for (int i = 0; i < waitMs && ! pumpDone.load(); ++i) ::usleep (1000);
        if (toNull && out >= 0 && pumpDone.load()) { ::close (out); out = -1; }
        running = false;
        return pumpDone.load();
    }

private:
    std::string file;
    size_t cap = 1 << 20, size = 0;
    int keep = 1;                                                 // [xrunlog] rotated files kept
    int fd = -1, in = -1, out = -1;
    bool waiting = false;                                         // [stickback] pump thread
    std::atomic<int> crashFd { -1 }, crashOut { -1 };
    std::atomic<bool> running { false };
    std::atomic<bool> stopping { false }, pumpDone { false };     // [grainpower] stop()
    char hold[kBuf];                                               // [drivesafety] lines not written yet: hold[0 .. held)
    std::atomic<size_t> held { 0 };

    bool openFile()
    {
        fd = ::open (file.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0666);
        if (fd < 0) return false;
        struct stat st {};
        size = ::fstat (fd, &st) == 0 ? (size_t) st.st_size : 0;
        return true;
    }
    void rotate()
    {
        syncFd (fd); ::close (fd); fd = -1; crashFd.store (-1);
        for (int i = keep - 1; i >= 1; --i)                             // [xrunlog] .1 -> .2 .. (the oldest is replaced)
            ::rename ((file + "." + std::to_string (i)).c_str(), (file + "." + std::to_string (i + 1)).c_str());
        ::rename (file.c_str(), (file + ".1").c_str());
        if (openFile()) crashFd.store (fd);
    }
    void gather (const char* s, size_t n)                          // pump thread
    {
        size_t h = held.load();
        if (waiting) { if (h + n <= kBuf) { std::memcpy (hold + h, s, n); held.store (h + n); } return; }   // [stickback]
        if (fd < 0) return;
        if (h + n > kBuf) { flush(); h = 0; }
        std::memcpy (hold + h, s, n);
        held.store (h + n);
    }
    void flush() { if (waiting) return; const size_t h = held.exchange (0); if (h > 0) toFile (hold, h); }
    void toFile (const char* s, size_t n)
    {
        if (fd < 0) return;
        if (size > 0 && size + n > cap) rotate();
        if (fd < 0) return;
        if (::write (fd, s, n) != (ssize_t) n) { ::close (fd); fd = -1; crashFd.store (-1); return; }   // stick gone / full
        size += n;
    }
    void pump()
    {
        char buf[4096];
        timespec last {}; ::clock_gettime (CLOCK_MONOTONIC, &last);
        bool dirty = false;
        for (;;)
        {
            pollfd pf { in, POLLIN, 0 };
            const int r = ::poll (&pf, 1, stopping.load() ? 100 : 1000);
            if (r == 0 && stopping.load()) break;                     // [grainpower] another process still holds a copy
            if (r > 0)
            {
                const ssize_t n = ::read (in, buf, sizeof buf);
                if (n <= 0) { if (n < 0 && errno == EINTR) continue; break; }
                (void) ::write (out, buf, (size_t) n);
                gather (buf, (size_t) n);
                dirty = true;
            }
            if (away.load() != waiting)                                 // [stickback] (this thread owns the file)
            {
                if (! waiting) { crashFd.store (-1); if (fd >= 0) ::close (fd); fd = -1; waiting = true; }
                else if (fd >= 0 || openFile()) { waiting = false; crashFd.store (fd); dirty = true; last.tv_sec = 0; }
            }
            timespec now {}; ::clock_gettime (CLOCK_MONOTONIC, &now);
            if (dirty && fd >= 0 && now.tv_sec - last.tv_sec >= flushSec.load()) { flush(); if (fd >= 0) syncFd (fd); dirty = false; last = now; }
        }
        flush();
        if (fd >= 0) { syncFd (fd); if (stopping.load()) { ::close (fd); fd = -1; } }   // [grainpower] closed on stop
        if (stopping.load()) { ::close (in); in = -1; }
        pumpDone = true;
    }
};
} // namespace bootmenu
