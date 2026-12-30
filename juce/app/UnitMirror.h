// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [ember16-612] The unit's own files EMBER16 needs on Linux 6.12, kept up to date in EMBER16's data folder by the
// STOCK build (6.12 cannot read the stock NAND: CONFIG_MTD is off, and the stock rootfs is not mounted there):
//   <data>/unitdata/   Toraiz_SP16.dat, padcalibration.xml, touchcalibration.xml, userTouchCalibration.xml: the copy
//                      of the unit's NAND files that pretest::unitdata already makes each start (read-only view of
//                      ubi7:data, into /tmp); stock itself never reads this folder (its resolve order is unchanged)
// [noStock] The stock skin and font (<data>/stock-gui) are no longer copied: EMBER16 draws from its own asset set. A
// stock-gui folder an older EMBER16 left in a data folder is not read and not deleted (the user's to remove).
// Rules: only in a boot-menu session (the data folder is the session's FAT folder bound over /root/data) and only when
// that folder really is FAT (never the NAND's UBIFS /root/data of a plain stock start); a file is written only when
// its source exists and differs (size or bytes), through <f>.tmp + rename; nothing is ever deleted (a source that was
// not reachable this time leaves the last copy). The 6.12 build reads these copies (pretest::unitdata::path ->
// <data>/unitdata). JUCE-free (Mac test: tools/unitmirror_test.sh).
#pragma once
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
#include <atomic>
#include <thread>
#ifdef __linux__
#include <sys/vfs.h>
#endif

namespace unitmirror
{
// the data folder may be written: FAT only (a boot-menu session's folder); never UBIFS (the NAND) or anything else
inline bool isFat (const char* dir)
{
#ifdef __linux__
    struct statfs f {};
    return ::statfs (dir, &f) == 0 && (long) f.f_type == 0x4d44;     // MSDOS_SUPER_MAGIC (vfat)
#else
    (void) dir; return false;
#endif
}
inline const char* kCalibDir = "unitdata";

struct Stats { int checked = 0, copied = 0, failed = 0; long long bytes = 0; };

inline int openRead (const std::string& p)
{
    int fd = -1;
#ifdef O_NOATIME
    fd = ::open (p.c_str(), O_RDONLY | O_NOATIME);          // no atime write on the unit's file systems
    if (fd < 0 && errno == EPERM)
#endif
        fd = ::open (p.c_str(), O_RDONLY);
    return fd;
}

inline bool readAll (const std::string& p, std::vector<char>& out, size_t cap)
{
    const int fd = openRead (p);
    if (fd < 0) return false;
    out.clear();
    char b[65536];
    ssize_t n;
    while ((n = ::read (fd, b, sizeof b)) > 0) { out.insert (out.end(), b, b + n); if (out.size() > cap) { ::close (fd); return false; } }
    ::close (fd);
    return n == 0;
}

// 0 = the same already, 1 = copied, -1 = failed (source unreadable, or the write failed). quick (the GUI tree, 2000
// files, between firmware changes: see syncGui): a copy of the same size counts as the same without reading either
// (no mtime test: with the unit's clock unset FAT stamps the copy older than the source); otherwise (and always for
// the small calibration files) the bytes are compared.
inline int syncFile (const std::string& src, const std::string& dst, Stats& st, bool quick = false, size_t cap = 16u << 20)
{
    ++st.checked;
    struct stat ss {}, ds {};
    if (::stat (src.c_str(), &ss) != 0 || ! S_ISREG (ss.st_mode)) return -1;
    if (::stat (dst.c_str(), &ds) == 0 && ds.st_size == ss.st_size)
    {
        if (quick) return 0;
        std::vector<char> a, b;
        if (readAll (src, a, cap) && readAll (dst, b, cap) && a == b) return 0;
    }
    std::vector<char> data;
    if (! readAll (src, data, cap)) { ++st.failed; return -1; }
    const std::string tmp = dst + ".tmp";
    const int fd = ::open (tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) { ++st.failed; return -1; }
    const bool ok = data.empty() || ::write (fd, data.data(), data.size()) == (ssize_t) data.size();
    const bool synced = ::fsync (fd) == 0;
    ::close (fd);
    if (! ok || ! synced || ::rename (tmp.c_str(), dst.c_str()) != 0) { ::unlink (tmp.c_str()); ++st.failed; return -1; }
    ++st.copied; st.bytes += (long long) data.size();
    return 1;
}

inline void mkdirs (const std::string& p)
{
    for (size_t i = 1; i <= p.size(); ++i)
        if (i == p.size() || p[i] == '/') ::mkdir (p.substr (0, i).c_str(), 0755);
}

// stop request (standby, quit): checked before every file; a stopped run leaves complete files only (tmp + rename)
inline std::atomic<bool>& stopFlag() { static std::atomic<bool> f { false }; return f; }

// the four calibration / settings files: from the fresh NAND copy (copyDir, made by pretest::unitdata), only those
// the copy really brought this run (bit i of `copiedBits` = files[i])
inline void syncCalibration (const std::string& copyDir, const std::string& dataDir, const char* const* files, int n,
                             int copiedBits, Stats& st)
{
    const std::string dst = dataDir + "/" + kCalibDir;
    mkdirs (dst);
    for (int i = 0; i < n && ! stopFlag().load(); ++i)
        if ((copiedBits >> i) & 1) syncFile (copyDir + "/" + files[i], dst + "/" + files[i], st);
}


// the background run (stock start-up) and its stop: standby and quit call stopAndJoin before remounting / exiting
inline std::thread& job() { static std::thread t; return t; }
inline void stopAndJoin()
{
    stopFlag() = true;
    if (job().joinable()) job().join();
}

inline std::string describe (const char* what, const Stats& st)
{
    char b[200];
    std::snprintf (b, sizeof b, "%s: %d file(s) checked, %d copied (%lld bytes), %d failed", what, st.checked, st.copied, st.bytes, st.failed);
    return b;
}
} // namespace unitmirror
