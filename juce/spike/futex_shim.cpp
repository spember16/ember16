// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// The Debian armel libstdc++ is built for armv5te, where ints are not lock-free, so it lacks the futex helpers that
// <future> uses when we compile for armv7-a (ints lock-free). These are our own two-function equivalents over the
// Linux futex system call. Our own code.
#include <future>
#include <cerrno>
#include <climits>
#include <ctime>
#include <sys/syscall.h>
#include <sys/time.h>
#include <unistd.h>
#include <linux/futex.h>

namespace std
{
bool __atomic_futex_unsigned_base::_M_futex_wait_until (unsigned* addr, unsigned val, bool has_timeout,
                                                         chrono::seconds s, chrono::nanoseconds ns)
{
    if (! has_timeout)
    {
        syscall (SYS_futex, addr, FUTEX_WAIT, val, nullptr);
        return true;
    }
    struct timeval tv;                                   // the deadline is on the system (realtime) clock
    gettimeofday (&tv, nullptr);
    struct timespec rt;
    rt.tv_sec = (time_t) (s.count() - tv.tv_sec);
    long nsec = (long) ns.count() - tv.tv_usec * 1000;
    if (nsec < 0) { nsec += 1000000000; --rt.tv_sec; }
    rt.tv_nsec = nsec;
    if (rt.tv_sec < 0) return false;
    if (syscall (SYS_futex, addr, FUTEX_WAIT, val, &rt) == -1 && errno == ETIMEDOUT) return false;
    return true;
}

void __atomic_futex_unsigned_base::_M_futex_notify_all (unsigned* addr)
{
    syscall (SYS_futex, addr, FUTEX_WAKE, INT_MAX);
}
}
