/* SPDX-License-Identifier: MIT
 * Copyright (C) 2026 the EMBER16 authors
 *
 * lib/dsp/e16_denormal.h: the denormal policy of EMBER16 Instruments.
 *
 *   POLICY: every audio core runs with flush-to-zero set (ARMv7 FPSCR.FZ bit 24; NEON always flushes; x86 FTZ + DAZ).
 *   The host sets it on the audio thread and on each mc::Pool helper (MultiCore.h setFtz) before any engine call, so an
 *   engine never sets or clears it. Engines may still add E16_ANTI_DENORMAL to feedback paths that are meant to
 *   decay to silence (so the result is the same on a core without FZ, e.g. a Mac test without the guard).
 *   Tests call e16_set_ftz() on their render thread to match the unit.
 */
#ifndef E16_DENORMAL_H
#define E16_DENORMAL_H

#if defined(__SSE2__)
#include <xmmintrin.h>
#endif

#define E16_ANTI_DENORMAL 1.0e-20f

static inline void e16_set_ftz(void)
{
#if defined(__arm__) && (!defined(__SOFTFP__) || defined(__ARM_NEON__))
    unsigned x;
    __asm__ volatile ("vmrs %0, fpscr" : "=r" (x));
    x |= 1u << 24;
    __asm__ volatile ("vmsr fpscr, %0" : : "r" (x));
#elif defined(__aarch64__)
    unsigned long x;
    __asm__ volatile ("mrs %0, fpcr" : "=r" (x));
    x |= 1ul << 24;
    __asm__ volatile ("msr fpcr, %0" : : "r" (x));
#elif defined(__SSE2__)
    _mm_setcsr (_mm_getcsr() | 0x8040);                 /* FTZ | DAZ */
#endif
}
/* 1 = FZ set, 0 = not, -1 = unknown on this CPU */
static inline int e16_ftz_on(void)
{
#if defined(__arm__) && (!defined(__SOFTFP__) || defined(__ARM_NEON__))
    unsigned x;
    __asm__ volatile ("vmrs %0, fpscr" : "=r" (x));
    return (int) (x >> 24 & 1u);
#elif defined(__aarch64__)
    unsigned long x;
    __asm__ volatile ("mrs %0, fpcr" : "=r" (x));
    return (int) (x >> 24 & 1ul);
#elif defined(__SSE2__)
    return (_mm_getcsr() & 0x8000) ? 1 : 0;
#else
    return -1;
#endif
}
/* true when x is a denormal (tests: count them in an engine's output) */
static inline int e16_is_denormal(float x) { return x != 0.0f && x > -1.17549435e-38f && x < 1.17549435e-38f; }

#endif /* E16_DENORMAL_H */
