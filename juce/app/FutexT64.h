// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [t64] The futex syscall number that matches this build's struct timespec.
// The 6.12 hard-float build (SP16_ABI=hf, Ubuntu 24.04 glibc 2.39) defaults to _TIME_BITS=64: time_t and tv_nsec's slot
// are 64-bit (timespec = 16 bytes). SYS_futex on 32-bit ARM is the old time32 call: it reads that timespec as
// { tv_sec = low 32 bits of the seconds, tv_nsec = HIGH 32 bits of the seconds = 0 }. Absolute deadlines lose their
// fraction (the MIDI sender then spins until the real deadline: MidiOut 16 % of a core on the unit, 2026-12-18) and
// relative timeouts below 1 s become 0 (the audio helpers' 100 us futex wait returns at once). glibc's own wrappers
// switch to the *_time64 syscalls by themselves; a raw syscall() does not. The stock build (softfp, 32-bit time_t, a
// sysroot without SYS_futex_time64) keeps SYS_futex: the preprocessor drops the other branch, no code changes there.
#pragma once
#if defined (__linux__)
#include <sys/syscall.h>
#include <time.h>
namespace sp16t64
{
#if defined (SYS_futex_time64)
constexpr long futexNr = sizeof (((struct timespec*) nullptr)->tv_sec) == 8 ? (long) SYS_futex_time64 : (long) SYS_futex;
#else
constexpr long futexNr = SYS_futex;
static_assert (sizeof (time_t) == sizeof (long), "64-bit time_t on 32-bit ARM needs SYS_futex_time64");
#endif
}
#endif
