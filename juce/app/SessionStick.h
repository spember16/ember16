// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [stickback] Linux 6.12: the stick EMBER16 itself runs from is pulled and put back while it plays (user 2026-12-31: "every pull can
// keep ember running but a replacing of the stick should refresh"). The program, its sounds and pictures are in RAM, so it plays on.
//   OUT   the drive is gone from /sys/block: its two mounts (the 6.12 init's /mnt/sp16 and our bind at the stock path) are taken off and
//         an empty READ-ONLY file system goes over both, so a save says "THE DRIVE IS NOT THERE" and never lands in RAM.
//   BACK  the same stick (its FAT volume number and name) is there again: mounted as the init did, bound at the stock path.
//   OTHER another stick: only at the stock path (projects, samples); the data folder does not follow, our settings are not written to it.
// A new mount, not the old one: the kernel gives a drive that comes back a new name, and what it kept of the old one is void.
// One look a second on its own thread; Shell asks for the news (take()). No JUCE: tools/sessionstick_test.cpp runs it on a made-up /sys.
#pragma once
#include "StickMount.h"

namespace stickmount
{
struct SessionOps
{
    std::string sys = "/sys", mounts = "/proc/mounts", session = "/mnt/sp16", at = "/media/usb1/sda1", data = "/root/data";
    int settleMs = 1500;
    std::function<std::string (const std::string& dev)> id;                                     // "" = cannot be read
    std::function<int (const std::string& dev, const std::string& at)> mount;                   // 0 or errno; as the init mounts it
    std::function<int (const std::string& from, const std::string& at)> bind;
    std::function<void (const std::string& at)> detach, cover;                                  // cover = empty, read-only
    std::function<void (const std::string& target)> relink;                                     // data -> target
    std::function<std::string()> linked;
    std::function<void()> leaving;
    std::function<void (const std::string&)> log;
};
// "/dev/sda" + the partition's number if it has one -> the drive's running number since the start (6.12), "" = unknown
inline std::string seqOf (const std::string& sys, const std::string& dev) { return readLine (sys + "/block/" + diskOf (dev) + "/diskseq"); }

class SessionStick
{
public:
    enum News { None = 0, Out = 1, Back = 2, Other = 3 };
    explicit SessionStick (SessionOps o) : ops (std::move (o)) {}
    ~SessionStick() { stop(); }

    // true = this session runs from a stick and is looked after from now on
    bool begin()
    {
        for (auto& m : mountTable (ops.mounts)) if (m.at == ops.session && m.dev.compare (0, 7, "/dev/sd") == 0) dev = m.dev.substr (5);
        if (dev.empty()) return false;
        mine = ops.id ("/dev/" + dev); seq = seqOf (ops.sys, dev); home = ops.linked();
        return true;
    }
    void start (int everyMs = 1000)
    {
        on = true;
        thread = std::thread ([this, everyMs]
        {
            std::unique_lock<std::mutex> l (mx);
            while (on) { l.unlock(); step(); l.lock(); wake.wait_for (l, std::chrono::milliseconds (everyMs), [this] { return ! on; }); }
        });
    }
    void stop() { { std::lock_guard<std::mutex> l (mx); on = false; } wake.notify_all(); if (thread.joinable()) thread.join(); }
    int take() { return news.exchange (None); }                            // UI thread: what happened since the last call (the newest)
    bool here() const { return state.load() == Back; }                      // our own stick is in

    void step()
    {
        if (! dev.empty())
        {
            if (exists (ops.sys + "/block/" + diskOf (dev)) && seqOf (ops.sys, dev) == seq) return;
            if (ops.leaving) ops.leaving();                                // the log stops writing to it first
            ops.detach (ops.at); ops.detach (ops.session);                 // (the session's is covered already with another stick in)
            ops.cover (ops.session); ops.cover (ops.at);
            say ("stick: " + dev + " was pulled: playing on without it");
            dev.clear(); bad.clear(); whole.clear(); tell (Out);
        }
        const auto c = candidates (ops.sys);
        { std::vector<std::string> still; for (auto& b : bad) if (std::find (c.begin(), c.end(), b) != c.end()) still.push_back (b); bad = still; }
        if (std::find (c.begin(), c.end(), whole) == c.end()) whole.clear();
        std::vector<std::string> ready;
        for (auto& d : c)
        {
            if (std::find (bad.begin(), bad.end(), d) != bad.end()) continue;
            if (d == diskOf (d))
            {   // a disk shows up before its partitions
                if (whole != d) { whole = d; wholeAt = std::chrono::steady_clock::now(); }
                if (std::chrono::steady_clock::now() - wholeAt < std::chrono::milliseconds (ops.settleMs)) continue;
            }
            ready.push_back (d);
        }
        for (int own = 1; own >= 0; --own)                                  // our own stick first, wherever it is in the list
            for (auto& d : ready)
            {
                const auto x = ops.id ("/dev/" + d);
                const bool same = ! mine.empty() && x == mine;
                if ((own == 1) != same || (x.empty() && ++tries < 5)) continue;
                const std::string to = same ? ops.session : ops.at;
                ops.detach (to);
                int e = ops.mount ("/dev/" + d, to);
                if (e == 0 && same)
                {
                    ops.detach (ops.at);
                    e = ops.bind (ops.session, ops.at);
                    if (e != 0) { ops.detach (ops.session); ops.cover (ops.at); }
                }
                if (e != 0) { ops.cover (to); if (++tries >= 5) { tries = 0; bad.push_back (d); say ("stick: " + d + " cannot be opened (" + std::strerror (e) + ")"); } continue; }      // (a stick may need a moment)
                ops.relink (same ? home : ops.session + "/no-data-folder");
                dev = d; seq = seqOf (ops.sys, d); tries = 0;
                say (same ? "stick: back as " + d + ": connected again" : "stick: another one is in (" + d + "): its projects and samples only, no settings written");
                tell (same ? Back : Other);
                return;
            }
    }
private:
    void say (const std::string& s) const { if (ops.log) ops.log (s); }
    void tell (News n) { state = n; news = n; }
    SessionOps ops;
    std::string dev, mine, seq, home, whole;
    std::vector<std::string> bad; int tries = 0;
    std::chrono::steady_clock::time_point wholeAt;
    std::atomic<int> news { None }, state { Back };
    std::mutex mx; std::condition_variable wake; bool on = false; std::thread thread;
};
inline SessionStick*& theSession() { static SessionStick* s = nullptr; return s; }     // UI thread; nullptr = not from a stick

// a FAT volume's number and name (boot sector); other file systems cannot start EMBER16: their first bytes will do
inline std::string volumeId (const std::string& dev)
{
    unsigned char b[512];
    const int fd = ::open (dev.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return "";
    const bool ok = ::read (fd, b, sizeof b) == (ssize_t) sizeof b; ::close (fd);
    if (! ok || b[510] != 0x55 || b[511] != 0xaa) return "";
    const int at = b[22] == 0 && b[23] == 0 ? 67 : 39;                      // FAT32 : FAT16
    char s[40]; int n = 0;
    for (int i = 0; i < 15; ++i) n += std::snprintf (s + n, sizeof s - (size_t) n, "%02x", b[at + i]);
    return s;
}
#if defined (__linux__)
inline SessionOps realSessionOps()
{
    SessionOps o;
    o.id = volumeId;
    o.mount = [] (const std::string& d, const std::string& at) { makeDirs (at); return ::mount (d.c_str(), at.c_str(), "vfat", MS_NOATIME, "umask=022,errors=remount-ro,flush") == 0 ? 0
                      : (errno == EROFS || errno == EACCES) && ::mount (d.c_str(), at.c_str(), "vfat", MS_NOATIME | MS_RDONLY, "umask=022") == 0 ? 0 : errno; };       // write protected: it can be read
    o.bind = [] (const std::string& from, const std::string& at) { makeDirs (at); return ::mount (from.c_str(), at.c_str(), nullptr, MS_BIND, nullptr) == 0 ? 0 : errno; };
    o.detach = [] (const std::string& at) { for (int i = 0; i < 4 && ::umount2 (at.c_str(), MNT_DETACH) == 0; ++i) {} };
    o.cover = [] (const std::string& at) { makeDirs (at); (void) ! ::mount ("stick-out", at.c_str(), "tmpfs", MS_RDONLY, "size=4k"); };
    o.linked = [data = o.data] { char b[512]; const ssize_t n = ::readlink (data.c_str(), b, sizeof b - 1); return std::string (b, n > 0 ? (size_t) n : 0); };
    o.relink = [data = o.data] (const std::string& t) { if (t.empty()) return; const auto tmp = data + ".new"; ::unlink (tmp.c_str()); if (::symlink (t.c_str(), tmp.c_str()) == 0) ::rename (tmp.c_str(), data.c_str()); };
    return o;
}
#endif
}
