// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [pcm] Native PCM sample storage (OPTIMIZATION_NOTES item 18 b). A decoded sample is kept in its file's own
// resolution - 16-bit as int16, 24-bit as packed 3-byte ints (or int32: setting pcm24 = wide), mono as ONE channel,
// float / 32-bit int / MP3 / our own recordings as float - and converted to float only where it is read (voices per
// block, UI views per column). The conversions are exact and the loader keeps a file native only after checking every
// sample converts back to the float JUCE's reader gave (src/pcmfmt.h), so every reader sees the floats it saw when
// samples were stored as float: output is bit-identical (tools/pcm_test.cpp, tools/multicore_test.cpp vs the base).
//
// pcm::View = a non-owning look at a sample (two channel pointers, the second = the first for mono, frames, format):
// TrackInfo / VoiceParams carry it; copying it is free. pcm::Buf = the owning storage in SampleData (one allocation,
// one spare zero frame after the end: interpolators read k + 1). Plain C++ (no JUCE): the voice tests use it.
#pragma once
#include "Simd.h"                                       // [optaudio]
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include "../../src/pcmfmt.h"

namespace pcm
{
enum Fmt : uint8_t { F32 = PCM_F32, S16 = PCM_S16, S24 = PCM_S24, S24W = PCM_S24W };

// one sample of format F (audio paths: the format is chosen once per block, outside the sample loop)
template <int F> inline float at (const void* p, int64_t i)
{
    if constexpr (F == S16) return pcm_s16 (p, i);
    else if constexpr (F == S24) return pcm_s24 (p, i);
    else if constexpr (F == S24W) return pcm_s24w (p, i);
    else return static_cast<const float*> (p)[i];
}

// [optaudio] frames [i, i + n) of one channel -> out, index clamped to the file [0, last]: at<F> of each, in one go
template <int F> inline void window (const void* p, int i, int n, int last, float* out)
{
    int k = 0;
    for (; k < n && i + k < 0; ++k) out[k] = at<F> (p, 0);
    const int in = std::min (n, last - i + 1);
#if SP16_SIMD
    if constexpr (F == S16)
        for (; k + 8 <= in; k += 8)
        {
            const int16x8_t v = vld1q_s16 (static_cast<const int16_t*> (p) + i + k);
            vst1q_f32 (out + k, vmulq_n_f32 (vcvtq_f32_s32 (vmovl_s16 (vget_low_s16 (v))), 1.0f / 32768.0f));
            vst1q_f32 (out + k + 4, vmulq_n_f32 (vcvtq_f32_s32 (vmovl_s16 (vget_high_s16 (v))), 1.0f / 32768.0f));
        }
    else if constexpr (F == S24)
        for (; k + 8 <= in; k += 8)
        {   // 24 bytes: low, middle, high byte apart, put together in the top 24 bits of a word
            const uint8x8x3_t v = vld3_u8 (static_cast<const uint8_t*> (p) + 3 * (i + k));
            const uint16x8_t hi = vorrq_u16 (vshll_n_u8 (v.val[2], 8), vmovl_u8 (v.val[1])), lo = vshll_n_u8 (v.val[0], 8);
            const int32x4_t a = vreinterpretq_s32_u32 (vorrq_u32 (vshll_n_u16 (vget_low_u16 (hi), 16), vmovl_u16 (vget_low_u16 (lo)))),
                            b = vreinterpretq_s32_u32 (vorrq_u32 (vshll_n_u16 (vget_high_u16 (hi), 16), vmovl_u16 (vget_high_u16 (lo))));
            vst1q_f32 (out + k, vmulq_n_f32 (vcvtq_f32_s32 (vshrq_n_s32 (a, 8)), 1.0f / 8388608.0f));
            vst1q_f32 (out + k + 4, vmulq_n_f32 (vcvtq_f32_s32 (vshrq_n_s32 (b, 8)), 1.0f / 8388608.0f));
        }
#endif
    for (; k < in; ++k) out[k] = at<F> (p, i + k);
    for (; k < n; ++k) out[k] = at<F> (p, last);
}

// storage settings (UI thread sets them from MachineSettings; read by the loader at the next decode)
inline std::atomic<bool>& keepFloat() { static std::atomic<bool> b { false }; return b; }   // sampleStorage = FLOAT (A/B)
inline std::atomic<bool>& wide24() { static std::atomic<bool> b { false }; return b; }      // pcm24 = wide (int32)

inline const char* fmtName (int f) { return f == S16 ? "16-bit" : f == S24 ? "24-bit" : f == S24W ? "24-bit (int32)" : "float"; }

struct View
{
    const void* ch[2] { nullptr, nullptr };
    int n = 0;                                    // frames (the spare frame after them is not counted)
    uint8_t fmt = F32;

    int getNumSamples() const { return n; }
    int getNumChannels() const { return ch[0] != nullptr ? 2 : 0; }   // always seen as stereo (mono: R = L), as before
    bool isMono() const { return ch[0] != nullptr && ch[0] == ch[1]; }
    bool empty() const { return ch[0] == nullptr || n <= 0; }
    const void* raw (int c) const { return ch[c & 1]; }
    // the float channel when stored as float (F32), else nullptr
    const float* floats (int c) const { return fmt == F32 ? static_cast<const float*> (ch[c & 1]) : nullptr; }
    float getSample (int c, int64_t i) const { return pcm_at (ch[c & 1], fmt, i); }
    void read (int c, int64_t start, int count, float* out) const { pcm_read (ch[c & 1], fmt, start, count, out); }
    float getMagnitude (int c, int start, int num) const
    {
        float m = 0.0f;
        for (int i = 0; i < num; ++i) m = std::max (m, std::fabs (getSample (c, (int64_t) start + i)));
        return m;
    }
    // the real bytes held (distinct channels x (frames + 1 spare) x bytes per sample)
    int64_t bytes() const { return empty() ? 0 : (int64_t) (isMono() ? 1 : 2) * ((int64_t) n + 1) * pcm_bytes (fmt); }
    int64_t channelBytes() const { return empty() ? 0 : ((int64_t) n + 1) * pcm_bytes (fmt); }
    // a view of float channels someone else owns (a recorder buffer, a test)
    static View ofFloat (const float* l, const float* r, int frames)
    {
        View v; v.ch[0] = l; v.ch[1] = r != nullptr ? r : l; v.n = l != nullptr ? frames : 0; v.fmt = F32; return v;
    }
};

class Buf : public View
{
public:
    Buf() = default;
    Buf (const Buf&) = delete;
    Buf& operator= (const Buf&) = delete;
    Buf (Buf&& o) noexcept { *this = std::move (o); }
    Buf& operator= (Buf&& o) noexcept
    {
        if (this != &o) { mem = std::move (o.mem); memSize = o.memSize; o.memSize = 0; static_cast<View&> (*this) = o; static_cast<View&> (o) = View(); }
        return *this;
    }

    // frames + 1 (the spare, zero) of `chans` (1 = mono: one channel, seen as two) in `f`, all zero
    void allocate (Fmt f, int chans, int frames)
    {
        frames = std::max (0, frames);
        const size_t pad = f == S24 ? 4 : 0;                       // the 24-bit read loads the byte before frame 0
        const size_t one = ((size_t) frames + 1) * (size_t) pcm_bytes (f) + pad;
        const int nc = chans <= 1 ? 1 : 2;
        memSize = one * (size_t) nc + 16;
        mem.reset (new uint8_t[memSize]);
        std::memset (mem.get(), 0, memSize);
        uint8_t* base = mem.get();
        while (((uintptr_t) base & 15) != 0) ++base;               // 16-byte aligned channels for the float paths
        ch[0] = base + pad; ch[1] = nc == 2 ? base + one + pad : ch[0];
        n = frames; fmt = f;
    }
    // [compat] float stereo storage of `frames` (+ the spare), as AudioBuffer::setSize + clear
    void setSize (int chans, int frames) { allocate (F32, chans < 2 ? 2 : chans, frames); }
    void clear() { if (mem) std::memset (mem.get(), 0, memSize); }
    void reset() { mem.reset(); memSize = 0; static_cast<View&> (*this) = View(); }
    // shorten the reported length (keeps the allocation; the frame after the new end is not zeroed)
    void setLength (int frames) { n = std::max (0, std::min (n, frames)); }
    void* rawWrite (int c) { return const_cast<void*> (ch[c & 1]); }
    float* getWritePointer (int c) { return fmt == F32 ? static_cast<float*> (rawWrite (c)) : nullptr; }
    void setSample (int c, int i, float v) { if (float* d = getWritePointer (c)) d[i] = v; }
    void applyGain (float g) { for (int c = 0; c < (isMono() ? 1 : 2); ++c) if (float* d = getWritePointer (c)) for (int i = 0; i < n; ++i) d[i] *= g; }
    View view() const { return *this; }
    // a copy of frames [from, from + count) of src, in src's own format (and channel count)
    void copyOf (const View& src, int from, int count)
    {
        allocate ((Fmt) src.fmt, src.isMono() ? 1 : 2, count);
        const size_t b = (size_t) pcm_bytes (src.fmt);
        for (int c = 0; c < (src.isMono() ? 1 : 2); ++c)
            std::memcpy (rawWrite (c), static_cast<const uint8_t*> (src.raw (c)) + (size_t) from * b, (size_t) count * b);
    }
    // src rotated left by k frames (frames k..n-1, then 0..k-1), in src's own format
    void rotatedOf (const View& src, int k)
    {
        const int len = src.getNumSamples();
        allocate ((Fmt) src.fmt, src.isMono() ? 1 : 2, len);
        const size_t b = (size_t) pcm_bytes (src.fmt);
        for (int c = 0; c < (src.isMono() ? 1 : 2); ++c)
        {
            auto* d = static_cast<uint8_t*> (rawWrite (c));
            const auto* q = static_cast<const uint8_t*> (src.raw (c));
            std::memcpy (d, q + (size_t) k * b, (size_t) (len - k) * b);
            if (k > 0) std::memcpy (d + (size_t) (len - k) * b, q, (size_t) k * b);
        }
    }

    // store frames [at, at + count) of channel c from floats, natively; false (nothing changed after the first failing
    // frame) when a value is not exactly representable in this format (the caller then goes float)
    bool put (int c, int at, const float* x, int count)
    {
        void* d = rawWrite (c);
        switch (fmt)
        {
            case S16:
            {
                auto* o = static_cast<int16_t*> (d) + at;
                for (int i = 0; i < count; ++i)
                {
                    const float y = x[i] * 32768.0f;
                    if (! (y >= -32768.0f && y <= 32767.0f)) return false;
                    const int16_t v = (int16_t) y;
                    o[i] = v;
                    const float back = pcm_s16 (o, i);
                    if (std::memcmp (&back, &x[i], 4) != 0) return false;    // bit for bit (also catches -0.0, NaN)
                }
                return true;
            }
            case S24:
            {
                auto* o = static_cast<uint8_t*> (d) + 3 * (size_t) at;
                for (int i = 0; i < count; ++i)
                {
                    const float y = x[i] * 8388608.0f;
                    if (! (y >= -8388608.0f && y <= 8388607.0f)) return false;
                    const int32_t v = (int32_t) y;
                    o[3 * i] = (uint8_t) v; o[3 * i + 1] = (uint8_t) (v >> 8); o[3 * i + 2] = (uint8_t) (v >> 16);
                    const float back = pcm_s24 (o, i);
                    if (std::memcmp (&back, &x[i], 4) != 0) return false;
                }
                return true;
            }
            case S24W:
            {
                auto* o = static_cast<int32_t*> (d) + at;
                for (int i = 0; i < count; ++i)
                {
                    const float y = x[i] * 8388608.0f;
                    if (! (y >= -8388608.0f && y <= 8388607.0f)) return false;
                    o[i] = (int32_t) y;
                    const float back = pcm_s24w (o, i);
                    if (std::memcmp (&back, &x[i], 4) != 0) return false;
                }
                return true;
            }
            default:
                std::memcpy (static_cast<float*> (d) + at, x, (size_t) count * 4);
                return true;
        }
    }

private:
    std::unique_ptr<uint8_t[]> mem;
    size_t memSize = 0;
};

// The storage a file of `bits` (integer when ! isFloat) gets natively (F32 = keep float)
inline Fmt nativeFor (int bits, bool isFloat)
{
    if (keepFloat().load() || isFloat || bits <= 0) return F32;
    if (bits <= 16) return S16;
    if (bits <= 24) return wide24().load() ? S24W : S24;
    return F32;                                                     // 32-bit int: float holds what the reader gives
}
} // namespace pcm
