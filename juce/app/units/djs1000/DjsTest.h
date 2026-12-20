// [djs-test] DJS-1000 smoke-test build (SP16_UNIT=djs1000, docs/DJS_TEST.md). Compiled in ONLY for that build: the
// SP-16 build never includes this file.
//
// What this build is: EMBER16's SP-16 app with every hardware write the DJS-1000 does not share switched off, so a
// DJS owner can see whether it starts, draws and reads the panel on a real unit, and send back the log.
// - The panel link is read only (src/panel.c): no TX frame, no driver setting changed, the touch strip not opened.
//   The boot menu's mute stays on, so the unit makes no sound.
// - No sound device is opened (src/audio.c), no filter DAC, no board line, no backlight write, no shell command.
// - GPU GRAPHICS and the overlay splash are off (X11 drawing only).
// - Its own mount namespace: /mnt/emmc and the unit's own /root/data (UBIFS) are read-only for this process and its
//   children. Writes can only reach the stick (the boot menu's per-app data folder).
// - It refuses to run unless the boot menu says BOOTMENU_UNIT=djs1000, and it quits by itself after a time limit
//   (djs_test.conf on the stick: minutes=N, 1..60, default 10), so a wrong key map can never leave the tester stuck.
//   SHIFT + BACK held 2 s also quits, if the DJS key map is right.
#pragma once
#ifndef SP16_UNIT_DJS1000
#error "DjsTest.h is for the SP16_UNIT=djs1000 build only"
#endif
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <sched.h>
#include <sys/mount.h>
#include <sys/statfs.h>
#include <unistd.h>

namespace djstest
{
inline void say (const std::string& s) { std::fprintf (stderr, "[djs] %s\n", s.c_str()); std::fflush (stderr); }

inline bool mounted (const char* mp)
{
    FILE* f = std::fopen ("/proc/mounts", "r");
    if (f == nullptr) return false;
    char line[512];
    bool hit = false;
    const std::string want = std::string (" ") + mp + " ";
    while (std::fgets (line, sizeof line, f) != nullptr) if (std::strstr (line, want.c_str()) != nullptr) hit = true;
    std::fclose (f);
    return hit;
}

// read-only view of one mount point in our private namespace; true = read-only now (or not mounted)
inline bool makeReadOnly (const char* mp)
{
    if (! mounted (mp)) { say (std::string (mp) + ": not mounted"); return true; }
    if (::mount ("none", mp, nullptr, MS_BIND | MS_REMOUNT | MS_RDONLY, nullptr) == 0) { say (std::string (mp) + ": read-only for this app"); return true; }
    const int e = errno;
    say (std::string (mp) + ": remount read-only FAILED, errno " + std::to_string (e));
    return false;
}

inline int minutesLimit (const char* stick)
{
    int m = 10;
    if (stick == nullptr) return m;
    FILE* f = std::fopen ((std::string (stick) + "/djs_test.conf").c_str(), "r");
    if (f == nullptr) return m;
    char line[128];
    while (std::fgets (line, sizeof line, f) != nullptr) if (std::strncmp (line, "minutes=", 8) == 0) m = std::atoi (line + 8);
    std::fclose (f);
    return m < 1 ? 1 : m > 60 ? 60 : m;
}

// Called first in main(), before JUCE or any thread starts (unshare(CLONE_NEWNS) needs a single-threaded process).
// Any failure ends the process before it touches the hardware.
inline void early()
{
    const char* unit = std::getenv ("BOOTMENU_UNIT");
    say ("EMBER16 DJS-1000 TEST BUILD: panel read-only, no sound, no internal-storage writes");
    if (unit == nullptr || std::strcmp (unit, "djs1000") != 0)
    {
        say (std::string ("refused: BOOTMENU_UNIT is '") + (unit != nullptr ? unit : "") + "', this build runs only on a DJS-1000 started from the boot menu");
        std::_Exit (3);
    }
    if (::unshare (CLONE_NEWNS) != 0) { say ("refused: no private mount namespace, errno " + std::to_string (errno)); std::_Exit (3); }
    if (::mount ("none", "/", nullptr, MS_REC | MS_PRIVATE, nullptr) != 0)
    {   // "/" is not a mount point in some roots (a chroot, the emulator): make each mount we change private instead
        const int e = errno;
        for (const char* mp : { "/mnt/emmc", "/root/data" })
            if (mounted (mp) && ::mount ("none", mp, nullptr, MS_REC | MS_PRIVATE, nullptr) != 0)
            { say (std::string ("refused: make-private ") + mp + " failed, errno " + std::to_string (errno)); std::_Exit (3); }
        say ("/ is not a mount point here (errno " + std::to_string (e) + "): /mnt/emmc and /root/data made private one by one");
    }
    bool ok = makeReadOnly ("/mnt/emmc");
    struct statfs st {};
    const long kUbifs = 0x24051905;
    if (::statfs ("/root/data", &st) == 0 && (long) st.f_type == kUbifs) ok = makeReadOnly ("/root/data") && ok;
    else say ("/root/data: not the unit's own (the boot menu's stick folder): writable");
    if (! ok) { say ("refused: internal storage could not be made read-only"); std::_Exit (3); }
}

// Called once the app runs: the time limit. quit() asks the app to close normally.
template <class Quit>
inline void startTimer (Quit quit)
{
    const int minutes = minutesLimit (std::getenv ("BOOTMENU_STICK"));
    say ("time limit " + std::to_string (minutes) + " min, then back to the boot menu (djs_test.conf: minutes=N)");
    std::thread ([minutes, quit]
    {
        ::sleep ((unsigned) minutes * 60u);
        say ("time limit reached: quitting to the boot menu");
        quit();
        ::sleep (8);
        say ("did not close in 8 s: exiting now");
        std::_Exit (0);
    }).detach();
}
} // namespace djstest
