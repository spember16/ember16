// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [stick612] USB drives on Linux 6.12. On stock, udev mounts a drive at /media/usb1/sda1 when it is plugged in and lazily
// unmounts it when it is pulled; the 6.12 initramfs has no udev, so nothing did (user 2026-12-22: "usb led is not turning
// on"). One small thread looks at /sys/block once a second and does the same at the same path (PLAT_STICK_DIR), so FILES,
// $Ext0 projects, plug-in folders, the USB lamp and USB STOP (all of them look at the path or at /proc/mounts) work as on
// stock. FAT and exFAT (the kernel has no HFS+ / NTFS). A session that itself runs from the stick is left alone.
// One drive at a time (stock's rule too). No JUCE: tools/stickmount_test.cpp runs it on a made-up /sys.
#pragma once
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <algorithm>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/mount.h>
#endif

namespace stickmount
{
// what the watcher needs from the system (the test brings its own)
struct Ops
{
    std::string sys = "/sys", mounts = "/proc/mounts", at = "/media/usb1/sda1";
    int settleMs = 1500;      // a disk shows up before its partitions: the disk itself is only tried when none came by then
    std::function<int (const std::string& dev, const std::string& at)> mount;   // 0 = done, else errno
    std::function<int (const std::string& at, bool gone)> unmount;              // gone = the drive was pulled
    std::function<void (const std::string&)> log;
};

inline std::string readLine (const std::string& path)
{
    char b[256] = "";
    if (auto* f = std::fopen (path.c_str(), "r")) { if (std::fgets (b, sizeof b, f) == nullptr) b[0] = 0; std::fclose (f); }
    std::string s (b);
    while (! s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
    return s;
}
inline std::vector<std::string> list (const std::string& dir)
{
    std::vector<std::string> v;
    if (auto* d = ::opendir (dir.c_str())) { while (auto* e = ::readdir (d)) if (e->d_name[0] != '.') v.push_back (e->d_name); ::closedir (d); }
    std::sort (v.begin(), v.end());
    return v;
}
inline bool exists (const std::string& p) { struct stat st; return ::stat (p.c_str(), &st) == 0; }

// the devices to try, in order: the partitions of each sd* disk, or the disk itself when it has none. empty disks
// (a card reader without a card: size 0) are no candidates
inline std::vector<std::string> candidates (const std::string& sys)
{
    std::vector<std::string> v;
    for (auto& d : list (sys + "/block"))
    {
        if (d.compare (0, 2, "sd") != 0 || std::atoll (readLine (sys + "/block/" + d + "/size").c_str()) <= 0) continue;
        bool parts = false;
        for (auto& p : list (sys + "/block/" + d))
            if (p.size() > d.size() && p.compare (0, d.size(), d) == 0) { v.push_back (p); parts = true; }
        if (! parts) v.push_back (d);
    }
    return v;
}
// the disk of a device name: sda1 -> sda
inline std::string diskOf (std::string dev) { while (! dev.empty() && dev.back() >= '0' && dev.back() <= '9') dev.pop_back(); return dev; }
// a USB storage device is there but its disk is not yet (Linux waits 1 s for a drive to settle)
inline bool enumerating (const std::string& sys)
{
    bool storage = false;
    for (auto& i : list (sys + "/bus/usb/devices"))
        if (i.find (':') != std::string::npos && readLine (sys + "/bus/usb/devices/" + i + "/bInterfaceClass") == "08") storage = true;
    if (! storage) return false;
    for (auto& d : list (sys + "/block")) if (d.compare (0, 2, "sd") == 0) return false;
    return true;
}
struct Mount { std::string dev, at; };
inline std::vector<Mount> mountTable (const std::string& file)
{
    std::vector<Mount> v;
    char line[1024], d[512], m[512];
    if (auto* f = std::fopen (file.c_str(), "r"))
    {
        while (std::fgets (line, sizeof line, f)) if (std::sscanf (line, "%511s %511s", d, m) == 2) v.push_back ({ d, m });
        std::fclose (f);
    }
    return v;
}

class Watcher
{
public:
    explicit Watcher (Ops o) : ops (std::move (o)) {}
    ~Watcher() { stop (false); }

    void start (int everyMs = 1000)
    {
        for (auto& m : mountTable (ops.mounts))                              // the session runs from a stick: not ours
            if (m.dev.compare (0, 7, "/dev/sd") == 0 && m.at != ops.at) { say ("usb drive: this session runs from " + m.dev + ": left alone"); idle = true; return; }
        on = true;
        thread = std::thread ([this, everyMs]
        {
            std::unique_lock<std::mutex> l (mx);
            while (on) { l.unlock(); step(); l.lock(); wake.wait_for (l, std::chrono::milliseconds (pending() ? 100 : everyMs), [this] { return ! on; }); }
        });
    }
    // at the end of the app: unmounted, so nothing is left unwritten on the drive
    void stop (bool unmountToo)
    {
        { std::lock_guard<std::mutex> l (mx); on = false; }
        wake.notify_all();
        if (thread.joinable()) thread.join();
        if (unmountToo && ! dev.empty()) { const int e = ops.unmount (ops.at, false); say ("usb drive: " + dev + (e == 0 ? " closed" : std::string (" not closed: ") + std::strerror (e))); dev.clear(); }
        mountedNow = false;
    }
    bool mounted() const { return mountedNow.load(); }
    bool pending() const { return ! mountedNow.load() && (settling.load() || enumerating (ops.sys)); }
    // the start: a project may name samples on the drive, so the first load waits for a drive that is on its way.
    // true = a drive is open. No drive plugged in = no wait
    bool waitFor (int ms) const
    {
        if (idle) return mounted();                                          // [emmc612] the session's own stick: nothing will be opened, no wait (was 4 s)
        // a disk is listed a moment before its size can be read: neither "on its way" nor to be tried yet. So a drive that
        // was on its way must look settled for 300 ms before the start gives up on it
        bool coming = false;
        for (int t = 0, quiet = 0; t < ms && ! mounted(); t += 20)
        {
            if (enumerating (ops.sys) || trying()) { coming = true; quiet = 0; }
            else if (! coming || (quiet += 20) > 300) break;
            std::this_thread::sleep_for (std::chrono::milliseconds (20));
        }
        return mounted();
    }

    void step()                                                             // one look (the thread's body; the test calls it)
    {
        if (! dev.empty())
        {
            if (exists (ops.sys + "/block/" + diskOf (dev))) return;
            const int e = ops.unmount (ops.at, true);
            say ("usb drive: " + dev + " was pulled" + (e == 0 ? "" : std::string (" (unmount: ") + std::strerror (e) + ")"));
            dev.clear(); mountedNow = false;
        }
        const auto c = candidates (ops.sys);
        settling = false;
        if (std::find (c.begin(), c.end(), whole) == c.end()) whole.clear();
        { std::vector<std::string> still; for (auto& b : bad) if (std::find (c.begin(), c.end(), b) != c.end()) still.push_back (b); bad = still; }
        for (auto& m : mountTable (ops.mounts))                             // opened by someone else at our place (by hand): take it over
            if (m.at == ops.at && m.dev.compare (0, 5, "/dev/") == 0) { dev = m.dev.substr (5); mountedNow = true; publishBad(); return; }
        for (auto& d : c)
        {
            if (std::find (bad.begin(), bad.end(), d) != bad.end()) continue;
            if (d == diskOf (d))
            {
                if (whole != d) { whole = d; wholeAt = std::chrono::steady_clock::now(); }
                if (std::chrono::steady_clock::now() - wholeAt < std::chrono::milliseconds (ops.settleMs)) { settling = true; continue; }
            }
            const int e = ops.mount ("/dev/" + d, ops.at);
            if (e == 0) { dev = d; mountedNow = true; say ("usb drive: " + d + " opened at " + ops.at); break; }
            bad.push_back (d);                                              // once per plug-in: not every second
            say ("usb drive: " + d + " cannot be opened (" + std::strerror (e) + "): FAT32 or exFAT is needed");
        }
        publishBad();
    }

private:
    bool trying() const { return (int) candidates (ops.sys).size() > badN.load(); }
    void publishBad() { badN = (int) bad.size(); }
    void say (const std::string& s) const { if (ops.log) ops.log (s); }
    Ops ops;
    std::string dev;                                                       // what we have open ("" = nothing)
    std::vector<std::string> bad;                                          // tried and refused, until they are pulled
    std::atomic<int> badN { 0 };
    std::atomic<bool> mountedNow { false }, settling { false };
    bool idle = false;                                                     // set in start(), before anyone waits
    std::string whole; std::chrono::steady_clock::time_point wholeAt;       // a disk without partitions (yet), since when
    std::mutex mx; std::condition_variable wake; bool on = false; std::thread thread;
};

#if defined (__linux__)
inline void makeDirs (const std::string& at)
{
    for (size_t i = 1; i <= at.size(); ++i) if (i == at.size() || at[i] == '/') ::mkdir (at.substr (0, i).c_str(), 0755);
}
inline Ops realOps (const char* at)
{
    Ops o; o.at = at;
    o.mount = [] (const std::string& dev, const std::string& dir)
    {
        makeDirs (dir);
        int e = 0;
        // stock's options (BOOT_SPEC 58: rw, everyone, shortname=mixed, utf8, noatime); flush = written out soon, as
        // stock's usefree-era kernel did, so a drive pulled without USB STOP loses little
        const struct { const char* fs; const char* opt; } t[] = { { "vfat", "fmask=0000,dmask=0000,shortname=mixed,utf8,flush" }, { "exfat", "fmask=0000,dmask=0000,iocharset=utf8" } };
        for (auto& x : t)
        {
            if (::mount (dev.c_str(), dir.c_str(), x.fs, MS_NOATIME, x.opt) == 0) return 0;
            if (e == 0 || errno != ENODEV) e = errno;
        }
        ::rmdir (dir.c_str());
        return e != 0 ? e : EINVAL;
    };
    o.unmount = [] (const std::string& dir, bool gone)
    {
        if (! gone) ::sync();
        int e = 0;
        if (::umount2 (dir.c_str(), gone ? MNT_DETACH : 0) != 0)
        {
            e = errno;
            if (! gone && e == EBUSY) e = ::mount (nullptr, dir.c_str(), nullptr, MS_REMOUNT | MS_RDONLY, nullptr) == 0 ? 0 : errno;   // still read somewhere: read-only will do
        }
        ::rmdir (dir.c_str());
        return e;
    };
    return o;
}
#endif
}
