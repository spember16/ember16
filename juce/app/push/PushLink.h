// [push2] The transport under the Push layer (docs/PUSH2_MAPPING.md section 8, "Order (revised 2026-12-17)"): bytes from
// Push in, bytes to Push out, connect / disconnect, and what the carrier can carry. Nothing above it knows the carrier.
//   NetTransport       B1: the EMBERLINE Bridge on the network (Home (b), built now)
//   LoopbackTransport  the Mac tests (and a stand-in while nothing is connected)
//   UsbHostTransport   Home (a), Push on the SP-16's USB host port: after the 6.12 kernel (not here)
// Threads: a transport's own receive thread (if any) only fills a lock-free ring; take() / send() run on the UI thread.
// Idle rule (OPTIMIZATION_NOTES idle CPU): no transport exists while the PUSH setting is OFF; NetTransport's thread
// sleeps in poll() with no timeout (0 wake-ups without traffic); pending() is one relaxed atomic load.
#pragma once
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <deque>
#include <string>
#include <thread>
#include <vector>
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include "PushFrame.h"
#include "PushProto.h"
extern "C" {
#include "../../../src/threads.h"      // thread_role: the receive thread runs as midi_in (cores 2-3, never the audio core)
}

namespace push
{
enum Caps : unsigned
{
    kCapLeds = 1,          // LED messages reach Push
    kCapSysex = 2,         // sysex reaches Push (palette, AT mode, strip): else the fallback colours (2.5)
    kCapChannels = 4,      // the MIDI channel is kept (native LED animation, 2.6)
    kCapDisplay = 8,       // the carrier takes display frames (Home (a) USB; Home (b) when the Bridge holds the display)
    kCapNoHeartbeat = 16,  // no HELLO / HELD heartbeats: the carrier sees the device itself (USB)
};

// One inbound item. Midi = raw bytes from Push (whole messages); the others are the Bridge's control messages.
struct Inbound
{
    enum Kind : uint8_t { Midi, Hello, Bye, Held } kind = Midi;
    int n = 0;
    uint8_t data[kVbanMaxData] {};
};

class Transport
{
public:
    virtual ~Transport() = default;
    virtual unsigned caps() const = 0;
    virtual const char* name() const = 0;
    virtual bool pending() const = 0;                         // something to take (cheap: the UI tick asks every 5 ms)
    virtual bool take (Inbound& out) = 0;                     // UI thread
    virtual void send (const uint8_t* midi, int n) = 0;       // to Push; UI thread
    virtual void ack (const char* /*text*/) {}                // READY to the Bridge; UI thread
    // the display (kCapDisplay): ready = a frame sent now reaches Push; sendFrame = one 960 x 160 BGR565 frame (UI
    // thread; the carrier copies what it needs before returning)
    virtual bool displayReady() const { return false; }
    virtual void sendFrame (const uint16_t* /*px*/) {}
    // [push2anim] the carrier needs a whole frame now (a new Bridge): the Core sends one even if nothing changed
    virtual bool needsFrame() const { return false; }
};

// Mac tests: feed() plays the Bridge, sent holds what EMBER16 sent to Push.
class LoopbackTransport : public Transport
{
public:
    explicit LoopbackTransport (unsigned c = kCapLeds | kCapSysex | kCapChannels) : capMask (c) {}
    unsigned caps() const override { return capMask; }
    const char* name() const override { return "LOOPBACK"; }
    bool pending() const override { return ! q.empty(); }
    bool take (Inbound& out) override { if (q.empty()) return false; out = q.front(); q.pop_front(); return true; }
    void send (const uint8_t* midi, int n) override { sent.insert (sent.end(), midi, midi + n); ++sends; }
    void ack (const char* text) override { acks.push_back (text); }
    bool displayReady() const override { return (capMask & kCapDisplay) != 0; }
    void sendFrame (const uint16_t* px) override { lastFrame.assign (px, px + kDispW * kDispH); ++frames; }
    std::vector<uint16_t> lastFrame;
    int frames = 0;
    void midi (std::initializer_list<int> bytes)
    {
        Inbound i; i.kind = Inbound::Midi;
        for (int b : bytes) i.data[i.n++] = (uint8_t) b;
        q.push_back (i);
    }
    void control (Inbound::Kind k, const uint8_t* p = nullptr, int n = 0)
    {
        Inbound i; i.kind = k; i.n = n;
        if (n > 0) std::memcpy (i.data, p, (size_t) n);
        q.push_back (i);
    }
    unsigned capMask;
    std::deque<Inbound> q;
    std::vector<uint8_t> sent;
    std::vector<std::string> acks;
    int sends = 0;
};

// B1. Listens on UDP kNetPort (6990, not VBAN's 6980) for the three PUSH2-* streams; sends PUSH2-OUT / PUSH2-CTL back to whoever sent the last
// HELLO (the Bridge's address and port). Single producer (the receive thread) / single consumer (UI) ring.
class NetTransport : public Transport
{
public:
    static constexpr int kRing = 64;                          // 64 x 1.4 KB; Push bursts are a few messages
    explicit NetTransport (int port = kNetPort) : udpPort (port) {}
    ~NetTransport() override { stop(); }
    bool start()
    {
        if (fd >= 0) return true;
        fd = ::socket (AF_INET, SOCK_DGRAM, 0);
        if (fd < 0) return false;
        const int one = 1;
        ::setsockopt (fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        sockaddr_in a {};
        a.sin_family = AF_INET; a.sin_port = htons ((uint16_t) udpPort); a.sin_addr.s_addr = htonl (INADDR_ANY);
        if (::bind (fd, (sockaddr*) &a, sizeof a) != 0 || ::pipe (wake) != 0) { ::close (fd); fd = -1; return false; }
        run.store (true);
        thr = std::thread ([this] { loop(); });
        return true;
    }
    void stop()
    {
        if (fd < 0) return;
        run.store (false);
        const char x = 0;
        if (::write (wake[1], &x, 1) < 0) {}
        if (thr.joinable()) thr.join();
        ::close (fd); ::close (wake[0]); ::close (wake[1]);
        fd = -1;
    }
    bool running() const { return fd >= 0; }
    unsigned caps() const override { return kCapLeds | kCapSysex | kCapChannels | kCapDisplay; }
    const char* name() const override { return "BRIDGE"; }
    // The Bridge says in its HELLO whether it holds Push's display ("HELLO 1 <ver> <fw> <power> <dsp 0/1>", the 6th word): Live
    // keeps the display interface while it runs with Push 2 as its control surface (spec 5.1), so this is often 0.
    bool displayReady() const override { return bridgeDisplay.load (std::memory_order_relaxed); }
    // Lines that changed (+ the rolling refresh) as PUSH2-DSP packets, then COMMIT (PushFrame.h)
    void sendFrame (const uint16_t* px) override
    {
        bool send[kDispH];
        if (wantKey.exchange (false)) diff.invalidate();
        diff.lines (px, send, nullptr, nullptr, spans);
        for (int y = 0; y < kDispH; ++y)                          // [push2anim] a changed line: its changed runs only
            if (send[y])
                for (int k = 0; k < spans[y].n; ++k)
                    packLine (dspSeq, y, px + y * kDispW, kVbanMaxData, [&] (const uint8_t* p, int n) { out (kStreamDsp, p, n); }, spans[y].a[k], spans[y].b[k]);
        uint8_t c[kDspHead];
        out (kStreamDsp, c, commitPacket (c, dspSeq++));
    }
    bool needsFrame() const override { return wantKey.load (std::memory_order_relaxed); }   // [push2anim]
    bool pending() const override { return head.load (std::memory_order_acquire) != tail.load (std::memory_order_relaxed); }
    bool take (Inbound& out) override
    {
        const unsigned t = tail.load (std::memory_order_relaxed);
        if (head.load (std::memory_order_acquire) == t) return false;
        out = ring[t % kRing];
        tail.store (t + 1, std::memory_order_release);
        return true;
    }
    void send (const uint8_t* midi, int n) override
    {
        while (n > 0)                                            // whole messages never split: callers send <= 1 KB at once
        {
            const int k = n < kVbanMaxData ? n : kVbanMaxData;
            out (kStreamOut, midi, k);
            midi += k; n -= k;
        }
    }
    void ack (const char* text) override { out (kStreamCtl, (const uint8_t*) text, (int) std::strlen (text)); }
    int dropped() const { return drops.load(); }
    int port() const { return udpPort; }
private:
    void out (const char* stream, const uint8_t* p, int n)
    {
        const uint64_t key = peerKey.load (std::memory_order_acquire);
        if (fd < 0 || key == 0) return;
        sockaddr_in to {};
        to.sin_family = AF_INET; to.sin_addr.s_addr = (uint32_t) (key >> 16); to.sin_port = (uint16_t) key;
        uint8_t pkt[kVbanHeader + kVbanMaxData];
        const int len = netPacket (pkt, stream, frame++, p, n);
        ::sendto (fd, pkt, (size_t) len, 0, (const sockaddr*) &to, sizeof to);
    }
    void loop()
    {
        thread_role ("midi_in");                                // controller input, as the MIDI-in thread
        uint8_t buf[kVbanHeader + kVbanMaxData + 4];
        pollfd p[2] = { { fd, POLLIN, 0 }, { wake[0], POLLIN, 0 } };
        while (run.load())
        {
            if (::poll (p, 2, -1) < 0) { if (errno == EINTR) continue; break; }
            if (p[1].revents) break;
            if (! (p[0].revents & POLLIN)) continue;
            sockaddr_in from {};
            socklen_t fl = sizeof from;
            const ssize_t n = ::recvfrom (fd, buf, sizeof buf, 0, (sockaddr*) &from, &fl);
            if (n <= 0) continue;
            const uint8_t* data = nullptr; int len = 0;
            const Stream s = netParse (buf, (int) n, data, len);
            Inbound::Kind k;
            if (s == Stream::In) k = Inbound::Midi;
            else if (s == Stream::Ctl && len >= 5 && ! std::memcmp (data, "HELLO", 5)) k = Inbound::Hello;
            else if (s == Stream::Ctl && len >= 3 && ! std::memcmp (data, "BYE", 3)) k = Inbound::Bye;
            else if (s == Stream::Ctl && len == kHeldBytes && ! std::memcmp (data, "HELD", 4)) k = Inbound::Held;
            else continue;                                       // anything else on 6980 is not ours (VBAN audio, pings)
            if (k == Inbound::Hello)                             // the Bridge's address + port (network order), one word
            {
                const uint64_t key = (uint64_t) from.sin_addr.s_addr << 16 | from.sin_port;
                peerKey.store (key, std::memory_order_release);
                wantKey.store (true);                            // [overnight] every HELLO (a new or a restarted Bridge): whole frame
                bridgeDisplay.store (helloDisplay (data, len), std::memory_order_relaxed);
            }
            if (k == Inbound::Bye) bridgeDisplay.store (false, std::memory_order_relaxed);
            const unsigned h = head.load (std::memory_order_relaxed);
            if (h - tail.load (std::memory_order_acquire) >= (unsigned) kRing) { ++drops; continue; }
            Inbound& slot = ring[h % kRing];
            slot.kind = k; slot.n = len;
            std::memcpy (slot.data, data, (size_t) len);
            head.store (h + 1, std::memory_order_release);
        }
    }
    // HELLO's 6th word (display held by the Bridge); older Bridges send 5 or fewer: no display
    static bool helloDisplay (const uint8_t* p, int n)
    {
        int field = 0; bool in = false;
        for (int i = 0; i < n; ++i)
        {
            const bool sp = p[i] == ' ';
            if (! sp && ! in) { ++field; if (field == 6) return p[i] == '1'; }
            in = ! sp;
        }
        return false;
    }
    FrameDiff diff;
    LineSpans spans[kDispH];                                     // [push2anim]
    uint16_t dspSeq = 0;
    std::atomic<bool> bridgeDisplay { false }, wantKey { true };
    int udpPort, fd = -1, wake[2] { -1, -1 };
    std::thread thr;
    std::atomic<bool> run { false };
    std::atomic<uint64_t> peerKey { 0 };
    uint32_t frame = 0;
    Inbound ring[kRing];
    std::atomic<unsigned> head { 0 }, tail { 0 };
    std::atomic<int> drops { 0 };
};
} // namespace push
