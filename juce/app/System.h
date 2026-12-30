// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [system] Machine-level behaviour stock keeps outside the pages: LCD backlight, screen saver, auto standby, the POWER
// button / standby hand-off, USB MASS STORAGE MODE and the INFORMATION figures. UI thread only (Shell's 5 ms timer).
//
// - LCD BRIGHTNESS 1..5 -> /dev/backlight ioctl 0x40047000 with 0x13, 0x2c, 0x5b, 0x9e, 0xf8; any other level -> 10
//   SCREEN SAVER is ON (setting 6 != 0x21) and the app is not busy, the backlight goes to raw 10 (dark, not off).
//   "busy" = an interface call we could not name (UNVERIFIED: we take "transport running").
//   with AUTO STANDBY ON (setting 7 != 0x31) and nothing busy, every IStandbyReqReceiver is told to go to standby.
//   Standby!") - the sub-MCU then cuts the power. Ours: panel_request_standby() is the only writer of that bit.
//   "/root/pdj/usb_gadget.sh mass_storage probe" (the script unmounts /mnt/emmc and exports /dev/mmcblk0); CANCEL on the
//   CONNECTING popup -> "/root/pdj/usb_gadget.sh midi probe" (removes the mass-storage gadget, remounts /mnt/emmc, MIDI
//   gadget back), the sample library is rescanned and DISK SPACE re-read.
// - DISK SPACE = statvfs("/mnt/emmc/") f_bsize * f_bfree / 2^30, "%.1f GB" (free space); Version No. = /tmp/release.txt.
#pragma once
#include "../../src/plat/plat_storage.h"        // [plat] the data / internal / stick paths
#include "../../src/plat/plat_board.h"          // [plat] the unit marker, the release file
#include <JuceHeader.h>
#include <functional>
#include <cstdio>
#include <cstring>
#include <sys/statvfs.h>
#include <sys/ioctl.h>
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>                     // [usbms] runShell
#include <sys/wait.h>                 // [usbms] runShell
#include "Log.h"
#include "Settings.h"
#include "SystemRules.h"
#include "../../src/plat/plat_display.h"     // [plat] the backlight device
extern "C" {
#include "../../src/sp16.h"
}

namespace sys
{
class Backlight
{
public:
    ~Backlight() { if (fd >= 0) plat_display_backlight_close (fd); }
    // level 1..5, or 0 = screen saver dark. Repeats are skipped. The emulator has no backlight: the ioctl only logs.
    void set (int level)
    {
        if (level == current) return;
        current = level;
        if (fd == -2) fd = plat_display_backlight_open();
        int raw = backlightRaw (level);
        const bool ok = fd >= 0 && plat_display_backlight_set (fd, raw) == 0;
        logLine ("backlight " + (level == 0 ? juce::String ("screen saver") : juce::String (level)) + " (raw " + juce::String (raw)
                 + (ok ? ")" : ", no " PLAT_BACKLIGHT_DEV ")"));
    }
    int level() const { return current; }
private:
    int fd = -2, current = -1;
};

// 16/1 (stock's default and blank project, emulator), BAR = 4/1 and STEP = 1/4 by the same rule (UNVERIFIED codes)
inline int patternQuantFromTree (const juce::ValueTree& root)
{
    const int v = (int) root.getProperty ("patternQuantizeUnit", 0x100001);
    return v == 0x10004 ? 0 : v == 0x40001 ? 1 : 2;              // 0 STEP, 1 BAR, 2 PATTERN
}
inline int patternQuantCode (int q) { return q == 0 ? 0x10004 : q == 1 ? 0x40001 : 0x100001; }
inline const char* patternQuantName (int q) { static const char* n[3] = { "STEP", "BAR", "PATTERN" }; return n[q < 0 || q > 2 ? 2 : q]; }

// Stock's resume file: every SAVE / CREATE NEW also writes the whole project to "<storage>/PIONEER DJ SAMPLER/System/
// data.rsm" (emulator 2026-11-26: same bytes as the saved .prj, written at the same moment). Its projectFilePath names
// the project stock was working on - the one it comes back to. Read only. (recent.list was never written in our runs.)
inline juce::String stockResumeProject()
{
    for (auto* root : { PLAT_EMMC_DIR "/PIONEER DJ SAMPLER", PLAT_STICK_DIR "/PIONEER DJ SAMPLER" })
    {
        juce::MemoryBlock f;
        if (! juce::File (root).getChildFile ("System/data.rsm").loadFileAsData (f) || f.getSize() < 9
            || std::memcmp (f.getData(), "vltrgzip", 8) != 0) continue;
        juce::MemoryInputStream in (static_cast<const char*> (f.getData()) + 8, f.getSize() - 8, false);
        juce::GZIPDecompressorInputStream z (&in, false, juce::GZIPDecompressorInputStream::zlibFormat);
        juce::MemoryOutputStream out; out.writeFromInputStream (z, -1);
        const auto tree = juce::ValueTree::readFromData (out.getData(), out.getDataSize());
        const auto path = tree["projectFilePath"].toString();
        if (path.isNotEmpty() && juce::File (path).existsAsFile()) return path;
    }
    return {};
}

inline juce::String diskSpace (const char* path = PLAT_EMMC_DIR "/")
{
    struct statvfs v {};
    if (::statvfs (path, &v) != 0) return "--";
    // [uipolish] the same words and units as FILES' INTERNAL bar (fops::sizeText): "830.4 MB FREE OF 7.27 GB"
    auto size = [] (double b)
    {
        if (b < 1024.0 * 1024.0 * 1024.0) return juce::String (b / 1048576.0, 1) + " MB";
        return juce::String (b / 1073741824.0, 2) + " GB";
    };
    return size ((double) v.f_bsize * (double) v.f_bavail) + " FREE OF " + size ((double) v.f_frsize * (double) v.f_blocks);
}

inline juce::String firmwareRelease()
{
    const auto r = juce::File (PLAT_FW_RELEASE_FILE).loadFileAsString().trim();
    return r.isEmpty() ? juce::String ("--.--") : r;
}

// USB MASS STORAGE MODE: stock's two shell commands. Only on the unit (the emulator has no gadget driver: logged only).
// Before the probe the caller has stopped the transport and released /mnt/emmc (no open file, no sample streaming);
// after it, /proc/mounts is checked: if /mnt/emmc is still mounted the mode is refused.
inline bool emmcMounted()
{
    // /proc files report size 0: read line by line with stdio, not through a sized read
    bool found = false;
    if (FILE* f = std::fopen ("/proc/mounts", "r"))
    {
        char line[512];
        while (! found && std::fgets (line, sizeof line, f)) found = std::strstr (line, " " PLAT_EMMC_DIR " ") != nullptr;
        std::fclose (f);
    }
    return found;
}
// the emulator's hardware shim sets SP16_PANEL_* in the app's environment; the unit never does
inline bool inEmulator() { return std::getenv ("SP16_PANEL_INPUT") != nullptr || std::getenv ("SP16_PANEL_TX") != nullptr; }
inline bool onUnit() { return ! inEmulator() && juce::File (PLAT_BOARD_UNIT_MARKER).existsAsFile(); }
// big mlockall'd process (page tables copied, locked pages turned copy-on-write); one audio block of > 65 ms with
// ~47 minor faults followed each "shell:" line on the unit 2026-11-29 (cause inferred, UNVERIFIED; the later XRUNs
// 3..8 are not explained by it). The child only execs or _exits. Not run anywhere today (the unit refuses the row).
inline int runShell (const juce::String& cmd)
{
    logLine ("shell: " + cmd);
    const char* c = cmd.toRawUTF8();
    const pid_t pid = ::vfork();
    if (pid == 0) { ::execl ("/bin/sh", "sh", "-c", c, (char*) nullptr); ::_exit (127); }
    if (pid < 0) { logLine ("shell: vfork failed"); return -1; }
    int st = 0;
    while (::waitpid (pid, &st, 0) < 0) if (errno != EINTR) { st = -1; break; }
    if (st != 0) logLine ("shell: exit status " + juce::String (st));
    return st;
}
} // namespace sys
