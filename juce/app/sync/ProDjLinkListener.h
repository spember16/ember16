// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// Pro DJ Link beat listener (see DjLink.h for the packet format).
#pragma once
#include <JuceHeader.h>
#include <thread>
#include "../Engine.h"
#include "../DjLink.h"
#include "../Settings.h"
#include "../Log.h"
#include "SyncFeed.h"

// Pro DJ Link: listens for beat packets on UDP 50001 (broadcast by the mixer and by playing CDJs) and drives the
// engine's tempo and beat lock. Runs only when SYNC SOURCE SELECT = PRO DJ LINK. Receive-only for now: we do not yet
// announce ourselves on the DJ network the way stock does.
class LinkListener final : public juce::Thread, public SyncFeed
{
public:
    // mode: PRO DJ LINK SYNC SETTING. BPM SYNC = tempo only; BEAT SYNC = tempo + beat; BAR SYNC = tempo + bar.
    LinkListener (Engine& e, ProDjLinkMode m) : juce::Thread ("ProDJLink"), engine (e) { name = "Pro DJ Link"; timeoutSec = 2.0; setMode (m); }

    void setMode (ProDjLinkMode m) { mode.store (m); engine.setLinkMode ((int) m); }
    ~LinkListener() override { stopThread (2000); }

    std::atomic<bool> socketOk { false };

    void run() override
    {
        thread_role ("sync");                                                   // [pretest] role
        juce::DatagramSocket sock (true);
        if (! sock.bindToPort (50001)) { logLine ("Pro DJ Link: port 50001 not available"); return; }
        socketOk = true;
        logLine ("Pro DJ Link: listening on 50001");
        uint8_t buf[1024];
        LinkSource src;
        while (! threadShouldExit())
        {
            if (sock.waitUntilReady (true, 200) != 1) continue;
            const int n = sock.read (buf, (int) sizeof buf, false);
            LinkBeat b;
            if (n <= 0 || ! parseLinkBeat (buf, (size_t) n, b)) continue;
            const double now = juce::Time::getMillisecondCounterHiRes() / 1000.0;
            if (b.device >= 1 && b.device <= 4) playerSeen[b.device - 1].store (now);   // [tidy2]
            if (! src.accept (b, now, masterPick.load())) continue;
            engine.setTempo (b.bpm);
            if (mode.load() != ProDjLinkMode::Bpm) engine.linkBeatArrived (b.beatInBar);
            bpm = b.bpm; device = b.device; lastBeatSec = now;
        }
    }

private:
    Engine& engine;
    std::atomic<ProDjLinkMode> mode { ProDjLinkMode::Bpm };
};


#ifdef SP16_TEST_FAKE_CDJ
// TEST BUILDS ONLY (the emulator has no network): a "CDJ" sending beat packets to ourselves over loopback.
inline void startFakeCdj (double bpm, double secs)
{
    logLine ("TEST: fake CDJ at " + juce::String (bpm, 2) + " for " + juce::String (secs, 0) + " s");
    std::thread ([bpm, secs]
    {
        juce::DatagramSocket out (false);
        uint8_t p[0x60] = {};
        std::memcpy (p, "Qspt1WmJOL", 10); p[0x0a] = 0x28; p[0x1f] = 1; p[0x21] = 2; p[0x23] = 0x3c; p[0x5f] = 2;
        const uint32_t nb = (uint32_t) std::lround (60000.0 / bpm), pitch = 0x100000; const unsigned b100 = (unsigned) std::lround (bpm * 100);
        p[0x24] = nb >> 24; p[0x25] = nb >> 16; p[0x26] = nb >> 8; p[0x27] = nb;
        p[0x54] = pitch >> 24; p[0x55] = pitch >> 16; p[0x56] = pitch >> 8; p[0x57] = pitch;
        p[0x5a] = b100 >> 8; p[0x5b] = b100 & 255;
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        for (int n = 0; (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0 < secs; ++n)
        {
            p[0x5c] = (uint8_t) (n % 4 + 1);
            out.write ("127.0.0.1", 50001, p, (int) sizeof p);
            const double next = t0 + (n + 1) * 60000.0 / bpm;
            while (juce::Time::getMillisecondCounterHiRes() < next) juce::Thread::sleep (1);
        }
        logLine ("TEST: fake CDJ stopped");
    }).detach();
}
#endif
