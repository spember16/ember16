/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [pcm] Native PCM sample storage formats (OPTIMIZATION_NOTES item 18 b). Header-only, C and C++ (juce/app/Pcm.h, the
 * waveform pyramid src/wavepyr.h). A sample is kept in RAM in its file's own resolution and converted to float only
 * where it is read. Every conversion is EXACT: an int16 times 2^-15 and an int24 times 2^-23 are representable floats,
 * and the loader stores a file natively only after checking, sample by sample, that the stored value converts back to
 * the very float JUCE's reader produced (else the file stays float). So every reader sees the same floats as before.
 *
 * Keep the multiply of a conversion in its own function (as here): folded into a caller's add / subtract by a compiler
 * that contracts across one expression (clang -ffp-contract=on) it would become a fused multiply-add and round
 * differently. The unit (Cortex-A9, VFPv3 / NEON) has no fused multiply-add at all. */
#ifndef PCMFMT_H
#define PCMFMT_H
#include <stdint.h>
#include <string.h>

enum { PCM_F32 = 0,      /* 32-bit float (float files, MP3, 32-bit int files, our own recordings) */
       PCM_S16 = 1,      /* int16 (8 / 16-bit files) */
       PCM_S24 = 2,      /* int24 packed, 3 bytes little-endian (24-bit files) */
       PCM_S24W = 3 };   /* int24 in an int32 (24-bit files when setting pcm24 = wide: A/B of the packed read) */

static inline int pcm_bytes(int fmt) { return fmt == PCM_S16 ? 2 : fmt == PCM_S24 ? 3 : 4; }

static inline float pcm_s16(const void *p, int64_t i) { return (float)((const int16_t *)p)[i] * (1.0f / 32768.0f); }
/* one 32-bit (unaligned) load of the byte before + the 3 bytes, the top 24 bits = the sample: the storage keeps 4 bytes
 * of padding before each 24-bit channel (Pcm.h Buf::allocate), so frame 0 reads inside the allocation */
static inline int32_t pcm_s24raw(const void *p, int64_t i)
{
    uint32_t w;
    memcpy(&w, (const uint8_t *)p + 3 * i - 1, 4);
    return (int32_t)w >> 8;
}
static inline float pcm_s24(const void *p, int64_t i) { return (float)pcm_s24raw(p, i) * (1.0f / 8388608.0f); }
static inline float pcm_s24w(const void *p, int64_t i) { return (float)((const int32_t *)p)[i] * (1.0f / 8388608.0f); }

/* one sample (any format): UI / loader paths. The audio paths pick the format once per block (Pcm.h pcm::at<F>). */
static inline float pcm_at(const void *p, int fmt, int64_t i)
{
    switch (fmt) {
    case PCM_S16: return pcm_s16(p, i);
    case PCM_S24: return pcm_s24(p, i);
    case PCM_S24W: return pcm_s24w(p, i);
    default: return ((const float *)p)[i];
    }
}

/* frames [i, i + n) of one channel -> out (float) */
static inline void pcm_read(const void *p, int fmt, int64_t i, int n, float *out)
{
    int k;
    switch (fmt) {
    case PCM_S16: for (k = 0; k < n; k++) out[k] = pcm_s16(p, i + k); break;
    case PCM_S24: for (k = 0; k < n; k++) out[k] = pcm_s24(p, i + k); break;
    case PCM_S24W: for (k = 0; k < n; k++) out[k] = pcm_s24w(p, i + k); break;
    default: { const float *s = (const float *)p + i; for (k = 0; k < n; k++) out[k] = s[k]; } break;
    }
}
#endif
