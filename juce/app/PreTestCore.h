// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [pretest] The JUCE-free parts of the pre-hardware-test work (Mac test: tools/pretest_diag_test.cpp):
// - unitdata: read-only fallback to the unit's own calibration / settings files in a boot-menu session,
// - the crash report's /proc/self/maps filter (async-signal-safe: no allocation, the caller's buffers),
// - SoC temperature parsing, the SHIFT + BACK quit hold, the start-up waits (stick in at power-on).
#pragma once
#include "../../src/plat/plat_storage.h"        // [plat] the data / internal / stick paths
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <functional>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>          // [touchcal] unit data copy
#include <sys/stat.h>
#ifdef __linux__
#include <poll.h>
#include <sched.h>
#include <signal.h>
#include <sys/mount.h>
#include <sys/vfs.h>
#include <sys/wait.h>
#endif

namespace pretest
{
// ------------------------------------------------------------------ unit data
// A boot-menu session maps /root/data to the stick folder <stick>/<id>-data/, so stock's Toraiz_SP16.dat,
// padcalibration.xml, touchcalibration.xml and userTouchCalibration.xml are not there. The unit's own copies (stock
// 1.60's, the installed base firmware) are read only: [touchcal] a copy made under the menu's bind mount (below), or
// through init's root /proc/1/root/root/data/<f> when init is outside our mount namespace. Rule per file: the stick folder's copy wins; else, in a boot-menu session,
// the unit's copy when readable; else the stick path (missing: defaults). Nothing is ever written through the
// fallback path (our files keep going to /root/data).
namespace unitdata
{
// [touchcal] When the menu does NOT unshare (2026-11-29 unit log: "mounts shared with the unit"), its bind of the stick
// folder sits on top of ubi7:data at /root/data in init's namespace too, so /proc/1/root/root/data is the stick as
// well. Then the unit's files are copied once per run, read only, into kCopyDir (tmpfs) by a forked child that sees
// under the stack in a mount namespace of its own: unshare(CLONE_NEWNS), every mount made private there (nothing it
// does can propagate back), the mounts over /root/data detached until UBIFS shows, that view remounted read only
// (MS_BIND | MS_REMOUNT | MS_RDONLY: this one mount in the child's namespace only; no atime write either), files
// opened O_RDONLY | O_NOATIME. No new UBIFS mount, init's and our namespace untouched, the NAND is never written.
enum Source { Missing = 0, Local = 1, Unit = 2, UnitCopy = 3 };
inline const char* kCopyDir = "/tmp/sp16app-unitdata";
inline const char* const kFiles[4] = { "Toraiz_SP16.dat", "padcalibration.xml", "touchcalibration.xml", "userTouchCalibration.xml" };
inline bool readable (const std::string& p) { return ::access (p.c_str(), R_OK) == 0; }
// Rule per file: the stick folder's copy wins; else (a boot-menu session) the copy of the unit's NAND file (copyDir),
// else the unit's file through init's root (unitRoot, when the menu gave us a namespace of our own); else the stick
// path (missing: defaults).
inline std::string resolve (const std::string& dataDir, const std::string& unitRoot, const char* name, bool allowUnit,
                            Source* src, const std::string& copyDir)
{
    const std::string local = dataDir + "/" + name;
    if (readable (local)) { if (src) *src = Local; return local; }
    if (allowUnit)
    {
        if (! copyDir.empty())
        {
            const std::string c = copyDir + "/" + name;
            if (readable (c)) { if (src) *src = UnitCopy; return c; }
        }
        const std::string u = unitRoot + PLAT_DATA_DIR "/" + name;
        if (readable (u)) { if (src) *src = Unit; return u; }
    }
    if (src) *src = Missing;
    return local;
}
inline std::string resolve (const std::string& dataDir, const std::string& unitRoot, const char* name, bool allowUnit, Source* src = nullptr)
{
    return resolve (dataDir, unitRoot, name, allowUnit, src, std::string());
}
inline bool session() { const char* v = std::getenv ("BOOTMENU_STICK"); return v != nullptr && *v; }

// --- the copy (no allocation in the child: fixed buffers, raw syscalls)
inline void cat (char* d, size_t cap, const char* a, const char* b = "", const char* c = "")
{
    size_t n = 0;
    for (const char* s : { a, b, c }) for (; *s && n + 1 < cap; ++s) d[n++] = *s;
    d[n] = 0;
}
inline void catNum (char* d, size_t cap, long v)
{
    char t[24]; int i = 0; bool neg = v < 0; unsigned long u = neg ? (unsigned long) -v : (unsigned long) v;
    do { t[i++] = (char) ('0' + u % 10); u /= 10; } while (u && i < 22);
    if (neg) t[i++] = '-';
    size_t n = std::strlen (d);
    while (i > 0 && n + 1 < cap) d[n++] = t[--i];
    d[n] = 0;
}
// copies srcDir/<f> -> dstDir/<f> for kFiles (at most 64 KB each, via <f>.tmp + rename); a file that is missing in
// srcDir is removed from dstDir. Returns the bit set of copied files (bit i = kFiles[i]). Async-signal-safe.
inline int copyFiles (const char* srcDir, const char* dstDir)
{
    int got = 0;
    static char buf[65536];
    for (int i = 0; i < 4; ++i)
    {
        char from[256], to[256], tmp[256];
        cat (from, sizeof from, srcDir, "/", kFiles[i]); cat (to, sizeof to, dstDir, "/", kFiles[i]); cat (tmp, sizeof tmp, to, ".tmp");
        (void) ::unlink (to);
        int fd = -1;
#ifdef O_NOATIME
        fd = ::open (from, O_RDONLY | O_NOATIME);
        if (fd < 0 && errno == EPERM)
#endif
            fd = ::open (from, O_RDONLY);
        if (fd < 0) continue;
        ssize_t n = 0, r;
        while (n < (ssize_t) sizeof buf && (r = ::read (fd, buf + n, sizeof buf - (size_t) n)) > 0) n += r;
        ::close (fd);
        if (n <= 0 || n >= (ssize_t) sizeof buf) continue;                       // empty or implausibly big
        const int out = ::open (tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (out < 0) continue;
        const bool ok = ::write (out, buf, (size_t) n) == n;
        ::close (out);
        if (ok && ::rename (tmp, to) == 0) got |= 1 << i; else (void) ::unlink (tmp);
    }
    return got;
}

struct CopyResult { bool tried = false; int files = 0; std::string how; };
inline CopyResult& copyResult() { static CopyResult r; return r; }

#ifdef __linux__
// the child: returns its status text in msg (fixed buffer), the copied-file bits as exit code
inline int copyChild (const char* dst, char* msg, size_t cap)
{
    const long kUbifs = 0x24051905;
    if (::unshare (CLONE_NEWNS) != 0) { cat (msg, cap, "unshare errno "); catNum (msg, cap, errno); return 0; }
    if (::mount ("none", "/", nullptr, MS_REC | MS_PRIVATE, nullptr) != 0)
    { cat (msg, cap, "make-rprivate errno "); catNum (msg, cap, errno); return 0; }        // never detach then
    struct statfs st {};
    int detached = 0;
    while (::statfs (PLAT_DATA_DIR, &st) == 0 && (long) st.f_type != kUbifs && detached < 4)
    {
        if (::umount2 (PLAT_DATA_DIR, MNT_DETACH) != 0) { cat (msg, cap, "detach errno "); catNum (msg, cap, errno); return 0; }
        ++detached;
    }
    if (::statfs (PLAT_DATA_DIR, &st) != 0 || (long) st.f_type != kUbifs) { cat (msg, cap, "no UBIFS under " PLAT_DATA_DIR); return 0; }
    const bool ro = ::mount ("none", PLAT_DATA_DIR, nullptr, MS_BIND | MS_REMOUNT | MS_RDONLY, nullptr) == 0;
    const int e = errno;
    const int got = copyFiles (PLAT_DATA_DIR, dst);
    cat (msg, cap, "ubi7:data seen under ");
    catNum (msg, cap, detached);
    cat (msg + std::strlen (msg), cap - std::strlen (msg), " mount(s) in a private namespace, ", ro ? "read-only view" : "remount ro errno ");
    if (! ro) { catNum (msg, cap, e); cat (msg + std::strlen (msg), cap - std::strlen (msg), " (read with O_NOATIME)"); }
    return got;
}
#endif

// once per run, in a boot-menu session: the copy of the unit's files (the result and its text: copyResult())
inline void copyUnitData()
{
    auto& r = copyResult();
    if (r.tried) return;
    r.tried = true;
#ifdef __linux__
    ::mkdir (kCopyDir, 0700);
    for (auto* f : kFiles) (void) ::unlink ((std::string (kCopyDir) + "/" + f).c_str());   // nothing from an earlier run
    int p[2];
    if (::pipe (p) != 0) { r.how = "pipe failed"; return; }
    const pid_t pid = ::fork();
    if (pid == 0)
    {
        ::close (p[0]);
        static char msg[256];
        msg[0] = 0;
        const int got = copyChild (kCopyDir, msg, sizeof msg);
        (void) ::write (p[1], msg, std::strlen (msg));
        ::_exit (got);
    }
    ::close (p[1]);
    if (pid < 0) { ::close (p[0]); r.how = "fork failed"; return; }
    char buf[256]; size_t n = 0;
    for (int waited = 0; waited < 3000 && n < sizeof buf - 1;)
    {
        pollfd pf { p[0], POLLIN, 0 };
        const int k = ::poll (&pf, 1, 100);
        waited += 100;
        if (k > 0) { const ssize_t m = ::read (p[0], buf + n, sizeof buf - 1 - n); if (m <= 0) break; n += (size_t) m; }
        else if (k < 0 && errno != EINTR) break;
    }
    ::close (p[0]);
    buf[n] = 0;
    int status = 0;
    pid_t w = 0;
    for (int i = 0; i < 20 && (w = ::waitpid (pid, &status, WNOHANG)) == 0; ++i) ::usleep (50000);
    if (w == 0) { ::kill (pid, SIGKILL); ::waitpid (pid, &status, 0); r.how = std::string ("copy timed out: ") + buf; return; }
    r.files = WIFEXITED (status) ? WEXITSTATUS (status) : 0;
    r.how = buf;
#else
    r.how = "not on the unit";
#endif
}
// a second try when the first (at start, possibly before the start-up waits saw ubi7:data mounted) copied nothing
inline bool recopyIfNeeded()
{
    auto& r = copyResult();
    if (! r.tried || r.files != 0) return false;
    const std::string first = r.how;
    r = CopyResult();
    copyUnitData();
    r.how += " (second try after the start-up waits; first: " + first + ")";
    return r.files != 0;
}
// the app's paths: /root/data, the NAND copy (made on the first call of a boot-menu session), unit root /proc/1/root
inline std::string path (const char* name, Source* src = nullptr)
{
#if SP16_PLAT_MAINLINE
    // [ember16-612] 6.12 has no NAND view: the data folder's own file wins, else the copy stock EMBER16 keeps in
    // <data>/unitdata (juce/app/UnitMirror.h), else missing (defaults)
    return resolve (PLAT_DATA_DIR, "/nonexistent-unit-root", name, true, src, PLAT_DATA_DIR "/unitdata");
#else
    const bool s = session();
    if (s) copyUnitData();
    return resolve (PLAT_DATA_DIR, "/proc/1/root", name, s, src, kCopyDir);
#endif
}
inline const char* sourceName (Source s)
{
    return s == Local ? "stick folder" : s == Unit ? "unit (read only, /proc/1/root" PLAT_DATA_DIR ")"
#if SP16_PLAT_MAINLINE
         : s == UnitCopy ? "unit NAND (the copy stock EMBER16 keeps in " PLAT_DATA_DIR "/unitdata)" : "none";
#else
         : s == UnitCopy ? "unit NAND (read-only copy of ubi7:data)" : "none";
#endif
}
// one log line: what the copy did, and which files it brought ("" outside a boot-menu session)
inline std::string copySummary()
{
    const auto& r = copyResult();
    if (! r.tried) return {};
    std::string t = "unit data: " + r.how + "; copied:";
    for (int i = 0; i < 4; ++i) t += std::string (" ") + kFiles[i] + ((r.files >> i) & 1 ? " yes," : " no,");
    t.pop_back();
    return t;
}
} // namespace unitdata

// ------------------------------------------------------------------ crash report: /proc/self/maps lines
inline unsigned long hexval (const char*& s)
{
    unsigned long v = 0;
    for (;; ++s)
    {
        const char c = *s;
        if (c >= '0' && c <= '9') v = v * 16 + (unsigned long) (c - '0');
        else if (c >= 'a' && c <= 'f') v = v * 16 + (unsigned long) (c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v = v * 16 + (unsigned long) (c - 'A' + 10);
        else return v;
    }
}
// Calls out(line, len) for every executable mapping (perms with 'x') that holds one of the addresses, and for the
// first executable mapping of `exeName` (our binary: its start decodes every frame of ours). No allocation.
template <typename Out>
inline int mapsLinesFor (const char* maps, size_t n, const unsigned long* addr, int naddr, const char* exeName, Out&& out)
{
    int lines = 0;
    bool exeDone = false;
    for (size_t i = 0; i < n;)
    {
        size_t e = i;
        while (e < n && maps[e] != '\n') ++e;
        const char* s = maps + i;
        const unsigned long a = hexval (s);
        unsigned long b = 0;
        bool x = false;
        if (*s == '-') { ++s; b = hexval (s); if (*s == ' ' && s + 4 < maps + e) x = s[3] == 'x'; }
        if (x)
        {
            bool hit = false;
            for (int k = 0; k < naddr && ! hit; ++k) hit = addr[k] >= a && addr[k] < b;
            bool exe = false;
            if (! exeDone && exeName != nullptr && *exeName)
            {
                const size_t el = std::strlen (exeName);
                exe = e - i >= el && std::memcmp (maps + e - el, exeName, el) == 0;
            }
            if (hit || exe) { out (maps + i, e - i); ++lines; if (exe) exeDone = true; }
        }
        i = e + 1;
    }
    return lines;
}

// ------------------------------------------------------------------ SoC temperature
// thermal_zone*/temp is millidegrees on current kernels; some old drivers report degrees. NaN = unreadable.
inline double parseTemp (const char* s)
{
    if (s == nullptr) return -1000.0;
    char* e = nullptr;
    const double v = std::strtod (s, &e);
    if (e == s) return -1000.0;
    if (v > 1000.0 || v < -1000.0) return v / 1000.0;
    return v;
}

// ------------------------------------------------------------------ quit combo
// SHIFT + BACK (the community template's quit combo), held kHold seconds: true once per hold. Releasing either key
// re-arms it.
struct QuitHold
{
    static constexpr double kHold = 2.0;
    double since = -1.0;
    bool fired = false;
    bool feed (bool shift, bool back, double now)
    {
        if (! (shift && back)) { since = -1.0; fired = false; return false; }
        if (since < 0.0) since = now;
        if (! fired && now - since >= kHold) { fired = true; return true; }
        return false;
    }
    bool holding() const { return since >= 0.0 && ! fired; }
};

// ------------------------------------------------------------------ start-up waits
// The stick can be in at power-on: the boot menu (and so we) may start while stock's boot is still mounting
// storage, loading modules and starting X. waitFor polls `ready` every 100 ms up to `timeout` seconds and returns the
// seconds waited (negative: gave up after -result seconds).
inline double monoNow() { timespec t {}; ::clock_gettime (CLOCK_MONOTONIC, &t); return (double) t.tv_sec + (double) t.tv_nsec * 1e-9; }
inline double waitFor (const std::function<bool()>& ready, double timeout, const std::function<void (double)>& sleeper = {})
{
    const double t0 = monoNow();
    double waited = 0.0;
    for (;;)
    {
        if (ready()) return waited;
        if (waited >= timeout) return -(waited > 0.0 ? waited : 1e-9);
        if (sleeper) sleeper (0.1); else ::usleep (100000);
        waited = sleeper ? waited + 0.1 : monoNow() - t0;
    }
}
inline bool fileHas (const char* path, const char* needle)
{
    bool found = false;
    if (FILE* f = std::fopen (path, "r"))
    {
        char line[512];
        while (! found && std::fgets (line, sizeof line, f)) found = std::strstr (line, needle) != nullptr;
        std::fclose (f);
    }
    return found;
}
} // namespace pretest
