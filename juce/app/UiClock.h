// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [optui] The Shell's tick. Linux (the unit): a timerfd in JUCE's own poll loop, so a tick is one wake of the UI thread. The
// juce::Timer it replaces has a thread of its own that wakes every 5 ms, posts a message through a socket pair and waits for
// the answer: 3 % of core 0 for that thread plus the message handling in the UI thread, doing nothing.
// The period can change (Shell: 5 ms, 20 ms when nothing happens); wake() ends a long period at once from any thread (the
// panel reader calls it on a touched control: src/panel.c panel_set_wake_fd). Elsewhere (Mac tests, X11): a juce::Timer.
#pragma once
#include <JuceHeader.h>
#include <functional>
#if defined (__linux__)
#include <sys/eventfd.h>
#include <sys/timerfd.h>
#include <unistd.h>
#endif

class UiClock
{
public:
    ~UiClock() { stop(); }

    void start (int ms, std::function<void()> fn)
    {
        stop();
        tick = std::move (fn);
       #if defined (__linux__)
        tfd = timerfd_create (CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
        wfd = eventfd (0, EFD_NONBLOCK | EFD_CLOEXEC);
        if (tfd >= 0 && wfd >= 0)
        {
            const auto drain = [this] (int fd) { uint64_t n; if (::read (fd, &n, sizeof n) > 0 && tick) tick(); };
            juce::LinuxEventLoop::registerFdCallback (tfd, drain);
            juce::LinuxEventLoop::registerFdCallback (wfd, drain);
            setPeriod (ms);
            return;
        }
        closeFds();
       #endif
        period = ms;
        timer.fn = [this] { if (tick) tick(); };
        timer.startTimer (ms);
    }

    void stop()
    {
        timer.stopTimer();
       #if defined (__linux__)
        if (tfd >= 0) juce::LinuxEventLoop::unregisterFdCallback (tfd);
        if (wfd >= 0) juce::LinuxEventLoop::unregisterFdCallback (wfd);
        closeFds();
       #endif
        period = 0;
    }

    // the next tick comes `ms` after this call, then every `ms`
    void setPeriod (int ms)
    {
        if (ms == period) return;
        period = ms;
       #if defined (__linux__)
        if (tfd >= 0)
        {
            itimerspec s {};
            s.it_value.tv_nsec = s.it_interval.tv_nsec = (long) ms * 1000000L;
            timerfd_settime (tfd, 0, &s, nullptr);
            return;
        }
       #endif
        timer.startTimer (ms);
    }
    int periodMs() const { return period; }

    // the descriptor to write 1 (uint64) to for a tick now; -1 = none (then the period stays short: see Shell)
    int wakeFd() const
    {
       #if defined (__linux__)
        return wfd;
       #else
        return -1;
       #endif
    }

private:
    struct T final : juce::Timer { std::function<void()> fn; void timerCallback() override { if (fn) fn(); } } timer;
    std::function<void()> tick;
    int period = 0;
   #if defined (__linux__)
    int tfd = -1, wfd = -1;
    void closeFds() { if (tfd >= 0) ::close (tfd); if (wfd >= 0) ::close (wfd); tfd = wfd = -1; }
   #endif
};
