// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [tracktypes] + [integrate] the audio input (LINE IN) as the app's consumers see it:
//   * ain::Capture (below), owned by the Engine: pulls sampling's capture ring (audio_capture_pull) ONCE per audio block
//     at the top of Engine::render;
//   * readers of that block: the sampling input stage (smp::InputTap: meter, recorder, monitor) and THRU tracks (LINE IN
//     through the track chain: FX, pan, mute, send, volume; continuous, not gated by pads / steps - UNVERIFIED stock).
// Without a capture device `audioInput()` / Capture give zeros (available() == false) and nothing is pulled.
//
// Contract (audio thread only, no allocation / locks):
//   * the engine calls beginBlock (n) once per audio block before any track renders; afterwards left() / right()
//     point at n samples (float -1..1, 44.1 kHz) of the input for THIS block, valid until the next beginBlock;
//   * available() = a capture device is open and delivering (false: buffers hold zeros);
//   * the capture side owns the device, its thread and any latency compensation.
#pragma once
#include <atomic>
#include <cstring>

namespace ain
{
constexpr int kMaxBlock = 512;

class Source
{
public:
    virtual ~Source() = default;
    virtual void beginBlock (int n) = 0;                 // audio thread: this block's input is ready after the call
    virtual const float* left() const = 0;
    virtual const float* right() const = 0;
    virtual bool available() const = 0;
};

// The stub: silence. The sampling agent replaces this with the capture ring (or registers its own Source).
class Silent final : public Source
{
public:
    void beginBlock (int) override {}
    const float* left() const override { return zeros; }
    const float* right() const override { return zeros; }
    bool available() const override { return false; }
private:
    float zeros[kMaxBlock] {};
};

// [integrate] the real input: the engine owns one, pulls the capture ring ONCE per audio block (beginBlock, at the top
// of Engine::render) and both readers use this block: the sampling input stage (meter, recorder, monitor) and THRU
// tracks (their track chain). pull = audio_capture_pull (set by SamplingService when LINE IN opened; nullptr = zeros).
class Capture final : public Source
{
public:
    using Pull = int (*) (float*, float*, int);
    void setPull (Pull p) { pull.store (p, std::memory_order_release); }
    // [integrate] stock's LimitterController mutes the input around a board limiter line switch (mix/Dsf.h LimitLine)
    void setMuted (bool m) { muted.store (m, std::memory_order_release); }
    void beginBlock (int n) override
    {
        n = n < kMaxBlock ? n : kMaxBlock;
        Pull p = pull.load (std::memory_order_acquire);
        if (p != nullptr)
        {
            p (l, r, n); live = true;                       // the ring is drained even while muted
            if (muted.load (std::memory_order_acquire)) { std::memset (l, 0, sizeof (float) * (size_t) n); std::memset (r, 0, sizeof (float) * (size_t) n); }
        }
        else if (live) { std::memset (l, 0, sizeof l); std::memset (r, 0, sizeof r); live = false; }
    }
    const float* left() const override { return l; }
    const float* right() const override { return r; }
    bool available() const override { return pull.load (std::memory_order_relaxed) != nullptr; }
private:
    std::atomic<Pull> pull { nullptr };
    std::atomic<bool> muted { false };                       // [integrate]
    bool live = false;
    float l[kMaxBlock] {}, r[kMaxBlock] {};
};

// The one input of the app. setSource (UI thread, before audio starts or while the engine waits a block) lets the
// capture side plug in its own Source; nullptr = back to silence.
inline std::atomic<Source*>& sourceSlot() { static std::atomic<Source*> s { nullptr }; return s; }
inline Source& audioInput()
{
    static Silent silent;
    Source* s = sourceSlot().load (std::memory_order_acquire);
    return s != nullptr ? *s : silent;
}
inline void setSource (Source* s) { sourceSlot().store (s, std::memory_order_release); }
}
