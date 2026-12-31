// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [drivesafety] Why a file could not be written, in words the user can act on. Asked only after a write failed (never
// while everything works): one empty file is made and removed in the folder. No JUCE: tools/drivecheck_test.cpp.
#pragma once
#include <cerrno>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <sys/statvfs.h>
#ifdef __linux__
#include <sys/statfs.h>
#endif
#include <unistd.h>

namespace drivecheck
{
enum class State { ok, full, locked, missing, other };
constexpr unsigned long long kFullBytes = 256 * 1024;                    // less than this free: a project may not fit
inline State fromErrno (int e)
{
    return e == ENOSPC || e == EDQUOT ? State::full : e == EROFS ? State::locked
         : e == ENOENT || e == ENODEV || e == ENXIO || e == ENOTDIR ? State::missing : e == 0 ? State::ok : State::other;
}
inline State look (const std::string& dir)
{
    struct stat st {};
    if (::stat (dir.c_str(), &st) != 0) return fromErrno (errno);
    if (! S_ISDIR (st.st_mode)) return State::missing;
#ifdef __linux__
    if (struct statfs f {}; ::statfs (dir.c_str(), &f) == 0 && (unsigned long) f.f_type == 0x01021994ul && (f.f_flags & ST_RDONLY) != 0) return State::missing;   // [stickback] tmpfs: the cover over a drive that is out
#endif
    struct statvfs v {};
    const bool have = ::statvfs (dir.c_str(), &v) == 0;
    if (have && (v.f_flag & ST_RDONLY) != 0) return State::locked;
    const auto p = dir + "/.sp16check.tmp";
    const int fd = ::open (p.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return fromErrno (errno);
    int e = ::write (fd, "x", 1) == 1 ? 0 : errno;
    if (::fsync (fd) != 0 && e == 0) e = errno;
    ::close (fd); ::unlink (p.c_str());
    if (e != 0) return fromErrno (e);
    return have && (unsigned long long) v.f_bavail * v.f_frsize < kFullBytes ? State::full : State::ok;
}
// the message after a failed write; `plain` = what was said before, for a failure with another cause. Two lines at most
inline std::string message (State s, const char* plain)
{
    switch (s)
    {
        case State::full:    return "THE DRIVE IS FULL\nDELETE SOMETHING, THEN SAVE AGAIN";
        case State::locked:  return "THE DRIVE IS LOCKED\nCHECK IT ON A COMPUTER";
        case State::missing: return "THE DRIVE IS NOT THERE\nPLUG IT IN, THEN SAVE AGAIN";
        case State::ok: case State::other: break;
    }
    return plain;
}
inline const char* name (State s) { return s == State::ok ? "ok" : s == State::full ? "full" : s == State::locked ? "locked (read-only)" : s == State::missing ? "missing" : "other"; }
}
