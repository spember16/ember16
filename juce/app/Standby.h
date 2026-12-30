// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [grainpower] The power-off (standby) sequence, in the order that keeps the unit quiet and the sticks clean
// (docs/ATLAS_COMPARE.md item 1, OPTIMIZATION_NOTES item 22(a)). Plain C++, no JUCE: the Shell hands in the real
// operations (Shell::goStandby), the Mac test (tools/bootmenu_test.cpp) fakes them and checks the order.
//   1. the audio outputs ramp to silence (~25 ms; the stream keeps running: closing it could click)
//   2. HARD MUTE (panel TX byte 0x66 bit 0, stock's before the standby bit) and wait until a frame carrying it went out
//   3. the mount points to make read-only are read, logged; then our logging stops and the log file is closed
//   4. sync, then every USB stick (/media/...) and /mnt/emmc remounted read-only (mount(2) MS_REMOUNT | MS_RDONLY; in a
//      boot-menu session we live in the menu's mount namespace, but a remount changes the shared superblock, so it
//      holds for init's view too). A failure leaves the filesystem writable, so it is noted straight into the closed
//      log file (lateNote) and the sequence goes on
//   5. only then the standby bit (TX 0x67 bit 0); the panel thread keeps sending frames until the power goes
// The project / sampling I/O wait before all this stays in the Shell.
//
// [powerdown] What keeps a stick from going read-only (unit logs before 2026-12-01: "remount read-only /media/usb1/sda1
// failed: Device or resource busy" every time). Linux 3.0 (the unit) do_remount_sb -> fs_may_remount_ro refuses a
// read-only remount (EBUSY) for exactly two kinds of open file on that filesystem, in ANY process and through ANY
// mount of the same device (the stick is also bind-mounted as /root/data in a boot-menu session):
//   - a regular file open for writing (O_WRONLY / O_RDWR; a shared writable mmap keeps such a file open too)
//   - an open file whose inode was unlinked ("(deleted)": opened read-only too, its blocks are only freed at the close)
// A cwd, read-only fds, read-only mmaps (sample files, dlopen'ed plug-in .so files) do NOT block a read-only remount;
// they block a full umount only. So before each remount: chdir("/") (free), a scan of every process's fds / maps /
// cwd matched by device number (st_dev, not by path: the /root/data bind shows other paths), our own blocking fds
// synced and replaced by /dev/null (dup2: the fd number stays valid for whoever holds it, the file is released), up
// to 4 tries with sync + short waits, and on failure the holders that are still there, by process, into the log.
// Holders in other processes (the boot menu's own bootmenu.log writer, the prime suspect) are only reported.
// Checked on a real kernel (tools/holders_linux_test.sh: Linux 7.0 in the build container, tmpfs): EBUSY exactly for a
// writable fd, a deleted-open fd and a rw-s map; not for a read-only fd / map or the cwd. The unit's 3.0 is from the
// kernel source (fs_may_remount_ro), not run there: UNVERIFIED on the unit until a log shows it.
// After a successful read-only remount nothing can be written to the stick, so the log has "... trying (holders: ...)"
// before the remount and "... failed ..." after a failure: "trying" with no "failed" after it = it went read-only.
#pragma once
#include "../../src/plat/plat_power.h"          // [plat] what standby makes read-only
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/mount.h>
#endif

namespace standby
{
// rw mounts to remount read-only from a mounts table (/proc/self/mounts text): USB sticks under /media/ and /mnt/emmc
struct Target { std::string dev, dir; };
inline std::vector<Target> roTargets (const std::string& table)
{
    std::vector<Target> out;
    size_t at = 0;
    while (at < table.size())
    {
        size_t e = table.find ('\n', at);
        if (e == std::string::npos) e = table.size();
        const std::string line = table.substr (at, e - at);
        at = e + 1;
        std::string f[4];
        size_t p = 0;
        for (int k = 0; k < 4; ++k)
        {
            while (p < line.size() && line[p] == ' ') ++p;
            const size_t q = line.find (' ', p);
            f[k] = line.substr (p, q == std::string::npos ? std::string::npos : q - p);
            p = q == std::string::npos ? line.size() : q;
        }
        const std::string& dir = f[1];
        const bool want = dir.rfind (PLAT_POWER_RO_PREFIX, 0) == 0 || dir == PLAT_POWER_RO_DIR;   // [plat]
        const bool rw = f[3] == "rw" || f[3].rfind ("rw,", 0) == 0;
        if (! want || ! rw) continue;
        bool dup = false;
        for (auto& t : out) dup = dup || t.dir == dir;
        if (! dup) out.push_back ({ f[0], dir });
    }
    return out;
}

// 0 = done, else errno
inline int remountReadOnly (const Target& t)
{
#ifdef __linux__
    if (::mount (t.dev.c_str(), t.dir.c_str(), nullptr, MS_REMOUNT | MS_RDONLY, nullptr) == 0) return 0;
    return errno;
#else
    (void) t;
    return ENOSYS;
#endif
}

// ---- [powerdown] who holds a filesystem: every process's fds, maps and cwd, matched by device number --------------
struct Holder
{
    int pid = 0, fd = -1;                                    // fd < 0: a mapping (fd -1) or the cwd (fd -2)
    std::string comm, path;
    bool write = false, deleted = false, own = false;
    bool blocksReadOnly() const { return fd != -2 && (write || deleted); }   // see the top of the file
    std::string text() const
    {
        std::string k = fd >= 0 ? "fd " + std::to_string (fd) : fd == -1 ? std::string ("map") : std::string ("cwd");
        return (own ? std::string ("ours") : "pid " + std::to_string (pid) + " " + comm) + " " + k + (write ? " w" : "")
               + (deleted ? " deleted" : "") + " " + path;
    }
};
// the device number's major / minor as /proc/<pid>/maps prints them (Linux encoding; macOS for the Mac test)
inline unsigned devMajor (dev_t d)
{
#ifdef __APPLE__
    return (unsigned) major (d);
#else
    const unsigned long long x = (unsigned long long) d;
    return (unsigned) (((x >> 8) & 0xfffu) | ((x >> 32) & ~0xfffull));
#endif
}
inline unsigned devMinor (dev_t d)
{
#ifdef __APPLE__
    return (unsigned) minor (d);
#else
    const unsigned long long x = (unsigned long long) d;
    return (unsigned) ((x & 0xffu) | ((x >> 12) & ~0xffull));
#endif
}
inline std::string readSmall (const std::string& path)
{
    std::string out;
    if (FILE* f = std::fopen (path.c_str(), "r"))
    {
        char b[512]; size_t n;
        while ((n = std::fread (b, 1, sizeof b, f)) > 0 && out.size() < 65536) out.append (b, n);
        std::fclose (f);
    }
    return out;
}
inline std::string linkText (const std::string& path)
{
    char b[1024];
    const ssize_t n = ::readlink (path.c_str(), b, sizeof b - 1);
    return n > 0 ? std::string (b, (size_t) n) : std::string();
}
inline bool endsWith (const std::string& s, const char* t) { const size_t n = std::strlen (t); return s.size() >= n && s.compare (s.size() - n, n, t) == 0; }
// fdinfo "flags:\t0100002" (octal): the access mode is the low two bits (1 = O_WRONLY, 2 = O_RDWR)
inline bool fdinfoWritable (const std::string& info)
{
    const size_t at = info.find ("flags:");
    if (at == std::string::npos) return false;
    const long fl = std::strtol (info.c_str() + at + 6, nullptr, 8);
    return (fl & 3) == 1 || (fl & 3) == 2;
}
// "/proc" (or a fake tree for the Mac test), the device the filesystem is on, our pid. Mappings come from the maps
// file's "major:minor" column (hex), compared with devMajor / devMinor; only blocking ones (rw-s, deleted) are listed.
inline std::vector<Holder> scanHolders (const std::string& proc, dev_t dev, unsigned devMajor, unsigned devMinor, int selfPid)
{
    std::vector<Holder> out;
    DIR* d = ::opendir (proc.c_str());
    if (d == nullptr) return out;
    while (dirent* e = ::readdir (d))
    {
        char* end = nullptr;
        const long pid = std::strtol (e->d_name, &end, 10);
        if (pid <= 0 || *end != 0) continue;
        const std::string base = proc + "/" + e->d_name;
        std::string comm = readSmall (base + "/comm");
        while (! comm.empty() && (comm.back() == '\n' || comm.back() == ' ')) comm.pop_back();
        const bool own = pid == selfPid;
        if (DIR* fds = ::opendir ((base + "/fd").c_str()))
        {
            while (dirent* f = ::readdir (fds))
            {
                const long fd = std::strtol (f->d_name, &end, 10);
                if (f->d_name[0] == '.' || *end != 0) continue;
                const std::string link = base + "/fd/" + f->d_name;
                struct stat st {};
                if (::stat (link.c_str(), &st) != 0 || st.st_dev != dev) continue;
                Holder h; h.pid = (int) pid; h.fd = (int) fd; h.comm = comm; h.own = own;
                h.path = linkText (link);
                h.deleted = endsWith (h.path, " (deleted)");
                h.write = S_ISREG (st.st_mode) && fdinfoWritable (readSmall (base + "/fdinfo/" + f->d_name));
                out.push_back (h);
            }
            ::closedir (fds);
        }
        {
            const std::string maps = readSmall (base + "/maps");
            size_t at = 0;
            std::string seen;
            while (at < maps.size())
            {
                size_t nl = maps.find ('\n', at); if (nl == std::string::npos) nl = maps.size();
                const std::string line = maps.substr (at, nl - at);
                at = nl + 1;
                char perms[8] = {}; unsigned ma = 0, mi = 0; int off = 0;
                if (std::sscanf (line.c_str(), "%*s %7s %*s %x:%x %*s %n", perms, &ma, &mi, &off) < 3 || ma != devMajor || mi != devMinor) continue;
                const std::string path = off > 0 && (size_t) off <= line.size() ? line.substr ((size_t) off) : std::string();
                const bool del = endsWith (path, " (deleted)"), w = perms[1] == 'w' && perms[3] == 's';
                if (! (del || w) || seen.find ("\n" + path + "\n") != std::string::npos) continue;
                seen += "\n" + path + "\n";
                Holder h; h.pid = (int) pid; h.fd = -1; h.comm = comm; h.own = own; h.path = path; h.write = w; h.deleted = del;
                out.push_back (h);
            }
        }
        {
            struct stat st {};
            const std::string cwd = base + "/cwd";
            if (::stat (cwd.c_str(), &st) == 0 && st.st_dev == dev)
            {
                Holder h; h.pid = (int) pid; h.fd = -2; h.comm = comm; h.own = own; h.path = linkText (cwd);
                out.push_back (h);
            }
        }
    }
    ::closedir (d);
    return out;
}
// our own blocking fds: synced, then /dev/null put in their place (dup2 keeps the number valid, so a thread still
// holding it writes nowhere instead of into a recycled fd). Returns how many were released.
inline int releaseOwn (const std::vector<Holder>& hs)
{
    int n = 0;
    const int nul = ::open ("/dev/null", O_RDWR);
    if (nul < 0) return 0;
    for (auto& h : hs)
        if (h.own && h.fd >= 0 && h.blocksReadOnly() && h.fd != nul)
        {
            (void) ::fsync (h.fd);
            if (::dup2 (nul, h.fd) >= 0) ++n;
        }
    ::close (nul);
    return n;
}
inline std::string describe (const std::vector<Holder>& hs, bool blockingOnly, size_t maxItems = 8)
{
    std::string s;
    size_t n = 0, total = 0;
    for (auto& h : hs)
    {
        if (blockingOnly && ! h.blocksReadOnly()) continue;
        ++total;
        if (n < maxItems) { s += (n ? "; " : "") + h.text(); ++n; }
    }
    if (total > n) s += "; +" + std::to_string (total - n) + " more";
    return total == 0 ? std::string ("none") : s;
}

struct Ops                                                   // (virtuals, not std::function: smaller code)
{
    virtual ~Ops() = default;
    virtual bool fadeAudio() = 0;                            // true = silent
    virtual void hardMute() = 0;
    virtual bool waitMuteSent() = 0;                         // true = a frame with the mute went out
    virtual void log (const std::string&) = 0;               // the app's log (until closeLog)
    virtual std::string mountsTable() = 0;
    virtual bool closeLog() = 0;                             // true = our log file synced + closed (false: none / timeout)
    virtual void syncAll() = 0;
    virtual int remount (const Target&) = 0;                 // 0 or errno
    virtual void lateNote (const std::string&) = 0;          // after closeLog: straight into the (closed) log file
    virtual void requestStandby() = 0;
    // [powerdown] before the remounts: leave the sticks (chdir "/"); per target: who holds it, release ours, wait
    virtual void leaveDirs() {}
    // [cleanoff] the boot menu's own log is open on one of these: let it go (while our log still works)
    virtual void releaseMenuLog (const std::vector<std::string>&) {}
    virtual std::vector<Holder> holders (const Target&) { return {}; }
    virtual int releaseOwnHolders (const std::vector<Holder>&) { return 0; }
    virtual void pauseMs (int) {}
    // [sp16boot] where our log file is ("" = none / unknown: the sticks under /media/ are taken as its home, as before)
    virtual std::string logFilePath() { return {}; }
};

// [sp16boot] the mount point that holds the log (remounted last, so the late notes still reach it). The boot menu may
// run from the internal eMMC (/mnt/emmc/sp16boot), so the log's home is not always a stick.
inline bool holdsLog (const std::string& dir, const std::string& logFile)
{
    if (logFile.empty()) return dir.rfind (PLAT_MEDIA_DIR, 0) == 0;
    return logFile.rfind (dir + "/", 0) == 0;
}

// [powerdown] one target read-only: holders, ours released, up to `tries` attempts (sync + 100 / 200 / 300 ms between
// EBUSY tries). `note` writes a line (the log, or straight into the closed log file). 0 or the last errno.
template <typename Note>
inline int remountWithRelease (Ops& o, const Target& t, Note note, int tries = 4)
{
    const auto before = o.holders (t);
    const int released = o.releaseOwnHolders (before);
    note ("standby: remount read-only " + t.dir + " trying (holders: " + describe (before, true) + "; ours released "
          + std::to_string (released) + ")");
    int e = o.remount (t);
    for (int k = 1; k < tries && e == EBUSY; ++k) { o.syncAll(); o.pauseMs (100 * k); e = o.remount (t); }
    if (e != 0)
        note ("standby: remount read-only " + t.dir + " failed: " + std::strerror (e) + " (left writable, synced); still held by: "
              + describe (o.holders (t), true) + " | all: " + describe (o.holders (t), false));
    return e;
}

// returns the number of mount points left writable
inline int run (Ops& o)
{
    const bool silent = o.fadeAudio();
    o.log (silent ? "standby: audio ramped to silence" : "standby: audio NOT confirmed silent (timeout), going on");
    o.hardMute();
    const bool sent = o.waitMuteSent();
    o.log (sent ? "standby: hard mute sent (TX 0x66 bit 0)" : "standby: hard mute frame NOT confirmed (no panel / timeout)");
    const auto targets = roTargets (o.mountsTable());
    std::string list;
    for (auto& t : targets) list += " " + t.dir;
    o.log ("standby: read-only next:" + (list.empty() ? std::string (" (none)") : list) + "; closing the log");
    o.leaveDirs();                                                // [powerdown] cwd off the sticks
    { std::vector<std::string> dirs; for (auto& t : targets) dirs.push_back (t.dir); o.releaseMenuLog (dirs); }   // [cleanoff] while we can still log
    const bool closed = o.closeLog();
    auto note = [&] (const std::string& s) { if (closed) o.lateNote (s); else o.log (s); };
    o.syncAll();
    int left = 0;
    std::vector<Target> order;                                    // [powerdown] the log's home last: notes still reach it
    const std::string logFile = o.logFilePath();                  // [sp16boot] a stick, or the eMMC (internal boot menu)
    for (auto& t : targets) if (! holdsLog (t.dir, logFile)) order.push_back (t);
    for (auto& t : targets) if (holdsLog (t.dir, logFile)) order.push_back (t);
    for (auto& t : order)
    {
        const int e = remountWithRelease (o, t, note);            // [powerdown] holders, release, retries
        if (e != 0) ++left;
        else if (! closed) o.log ("standby: " + t.dir + " read-only");
    }
    if (! closed) o.log ("standby: standby bit (TX 0x67 bit 0)");
    o.requestStandby();
    return left;
}
}
