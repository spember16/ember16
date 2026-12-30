// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [vban] NETWORK AUDIO: the SP-16's audio out of the ethernet port as VBAN streams (VB-Audio's free network audio
// protocol, received by Voicemeeter and other VBAN apps; spec: VBANProtocol_Specifications.pdf revision 13, "public and
// free, it can be implemented by any developers or companies", the PCM AUDIO protocol is in that free licence).
// A packet = a 28-byte header ("VBAN", SR index | sub protocol, samples - 1, channels - 1, data type | codec, a 16-char
// stream name, a 32-bit frame counter, little endian) + interleaved PCM, data <= 1436 bytes, <= 256 samples. UDP port
// 6980 by default. VBAN has no clock: the receiver follows the sender's rate (Voicemeeter resamples to its engine).
// Ours sends 24-bit PCM at 44.1 kHz (SR index 16) in streams of up to 8 channels (Voicemeeter's limit per stream):
//   OUTPUTS  one stream "SP16-OUTS": MAIN L, MAIN R, OUT 3 .. OUT 8 (what the rear jacks carry)
//   TRACKS   "SP16-MASTER" (2 ch) + "SP16-T01-04" .. "SP16-T13-16" (8 ch each: four tracks, L R L R ...),
//            each track post volume / pan / mute, pre master (as the RENDER AUDIO stems)
//            + "SP16-BUSES" (6 ch, [netbus] 2026-12-15): FX RETURN L R (the send effect's return as it enters the master),
//            PHONES L R (the headphone mix before the volume pot), INPUT L R (the dry converter input) = 40 channels
// Every stream sends 48-sample packets (~1.1 ms; [netbus] the master was 224 = ~5 ms).
// The audio thread only copies samples into lock-free FIFOs (Tap::trackPiece / pushBlock, as rnd::Tap); a sender
// thread packs and sends, so the audio never waits on the network. A full FIFO drops (counted).
// [netpace] 2026-12-21: the sender sends by a schedule (juce/app/NetPace.h: one packet per stream every 48 samples of
// the CPU clock, slaved to the audio), sleeping to the due time; thread role netaudio = FIFO 70 on core 0 (src/threads.h
// says why). FIFO drops, late sends and audio stalls are counted (vban::session(), the "alive:" line) and logged with a
// timestamp when they happen (one line per burst, at most one per 10 s: src/xrunlog.h). FIFO depth stays 8192 frames
// (~186 ms): no drop was ever seen, and a sender that is ~186 ms late is broken, not short of buffer.
#pragma once
#include <JuceHeader.h>
#include <atomic>
#include <cstring>
#include <memory>
#include <vector>
#include <string>
#include <cstdio>
#include <cerrno>
#include "../../src/threads.h"   // thread_role
#include "../../src/xrunlog.h"   // [netpace] timestamped, rate-limited trouble lines
#include "NetPace.h"             // [netpace] the send schedule
#include "NetPack.h"             // [netopt] float -> 24-bit, the silence tests
#include "Simd.h"                // [optaudio]
#include "Log.h"
#include <time.h>
#include <ifaddrs.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <net/if.h>

namespace vban
{
constexpr int kPort = 6980, kHeader = 28, kMaxData = 1436, kSrIndex44100 = 16, kInt24 = 0x02;
// the header (JUCE-free; tools/vban_test.cpp)
inline void header (uint8_t* p, int samples, int channels, const char* name, uint32_t frame)
{
    p[0] = 'V'; p[1] = 'B'; p[2] = 'A'; p[3] = 'N';
    p[4] = (uint8_t) kSrIndex44100;                  // sub protocol 0 = AUDIO
    p[5] = (uint8_t) (samples - 1);
    p[6] = (uint8_t) (channels - 1);
    p[7] = (uint8_t) kInt24;                         // codec 0 = PCM
    std::memset (p + 8, 0, 16);
    for (int i = 0; i < 16 && name[i]; ++i) p[8 + i] = (uint8_t) name[i];
    p[24] = (uint8_t) frame; p[25] = (uint8_t) (frame >> 8); p[26] = (uint8_t) (frame >> 16); p[27] = (uint8_t) (frame >> 24);
}
// [opt] -1 .. 1 -> a 24-bit value, clipped, rounded half away from zero (was std::lrint: a library call per sample,
// 1.5 M a second in TRACKS mode; at most 1 LSB apart, only on exact halves). The packets use netpack::pack24 (the same
// values, eight at a time)
using netpack::to24;
inline void put24 (uint8_t* p, float v)              // -1 .. 1 -> 24-bit little endian, clipped
{
    const int32_t s = to24 (v);
    p[0] = (uint8_t) s; p[1] = (uint8_t) (s >> 8); p[2] = (uint8_t) (s >> 16);
}
// samples per packet for a channel count: as many as fit (<= 256), a multiple of 16
inline int samplesPerPacket (int channels) { int n = kMaxData / (3 * channels); n = n > 48 ? 48 : n; return n - n % 16; }   // [netbus] <= 48: ~1 ms

// [aes67] the RTP side (AES67 style; the PTP clock comes later): RTP v2, payload type 96 = L24 (24-bit big endian),
// 48 samples a packet (1.09 ms at 44.1 kHz), the RTP timestamp = the stream's sample count, one multicast group per
// stream (239.69.<this unit's last address byte>.<stream 1..5>, port 5004) or unicast to the target; each stream is
// announced by SAP (RFC 2974: 239.255.255.255:9875, every 30 s) with an SDP naming it (s=SP16-OUTS ...) and its
// format, so receivers find it by name. SSRC = the SDP session id, so a receiver maps packets to announcements.
namespace aes67
{
constexpr int kRtpPort = 5004, kSapPort = 9875, kRtpHeader = 12, kSamples = 48, kPayloadType = 96;
inline void rtpHeader (uint8_t* p, uint16_t seq, uint32_t ts, uint32_t ssrc)
{
    p[0] = 0x80; p[1] = (uint8_t) kPayloadType;
    p[2] = (uint8_t) (seq >> 8); p[3] = (uint8_t) seq;
    p[4] = (uint8_t) (ts >> 24); p[5] = (uint8_t) (ts >> 16); p[6] = (uint8_t) (ts >> 8); p[7] = (uint8_t) ts;
    p[8] = (uint8_t) (ssrc >> 24); p[9] = (uint8_t) (ssrc >> 16); p[10] = (uint8_t) (ssrc >> 8); p[11] = (uint8_t) ssrc;
}
inline void putL24 (uint8_t* p, float v)              // -1 .. 1 -> 24-bit BIG endian (network order), clipped
{
    const int32_t s = vban::to24 (v);
    p[0] = (uint8_t) (s >> 16); p[1] = (uint8_t) (s >> 8); p[2] = (uint8_t) s;
}
inline std::string sdp (const std::string& name, uint32_t ssrc, const std::string& from, const std::string& group, int port, int channels, int rate)
{
    std::string g = group.rfind ("239.", 0) == 0 ? group + "/16" : group;           // multicast: TTL
    return "v=0\r\no=- " + std::to_string (ssrc) + " 0 IN IP4 " + from + "\r\ns=" + name + "\r\nc=IN IP4 " + g
           + "\r\nt=0 0\r\nm=audio " + std::to_string (port) + " RTP/AVP " + std::to_string (kPayloadType)
           + "\r\na=rtpmap:" + std::to_string (kPayloadType) + " L24/" + std::to_string (rate) + "/" + std::to_string (channels)
           + "\r\na=framecount:" + std::to_string (kSamples) + "\r\na=recvonly\r\na=mediaclk:direct=0\r\n";
}
// a SAP announcement (v1, IPv4 source, no auth) carrying the SDP
inline std::vector<uint8_t> sap (uint16_t msgId, const std::string& fromIp, const std::string& sdpText)
{
    std::vector<uint8_t> p { 0x20, 0x00, (uint8_t) (msgId >> 8), (uint8_t) msgId };
    unsigned a = 0, b = 0, c = 0, d = 0;
    std::sscanf (fromIp.c_str(), "%u.%u.%u.%u", &a, &b, &c, &d);
    p.insert (p.end(), { (uint8_t) a, (uint8_t) b, (uint8_t) c, (uint8_t) d });
    const char type[] = "application/sdp";
    p.insert (p.end(), type, type + sizeof type);                                   // with its 0
    p.insert (p.end(), sdpText.begin(), sdpText.end());
    return p;
}
}

enum Mode { Off = 0, Outputs = 1, Tracks = 2 };
// [netpace] the session's totals over every Tap (a Tap is rebuilt on each NETWORK AUDIO change and gone before quit):
// the "alive:" line and the quit / standby summary read these
struct Session
{
    std::atomic<int64_t> packets { 0 }, late { 0 }, droppedFrames { 0 }, stalls { 0 }, nudges { 0 };
    std::atomic<int> lateMaxUs { 0 }, lateWorstUs { 0 };     // lateMaxUs: since the last alive line (exchange 0)
};
inline Session& session() { static Session s; return s; }
// the alive line's part: "vban packets N late L (max M ms) drops D frames stalls S nudges U" (nudges: the schedule moved
// to follow the codec clock / late audio, NetPace.h: a slow steady count is normal, a fast one = audio arriving unevenly)
inline juce::String sessionAlive()
{
    auto& z = session();
    const int mx = z.lateMaxUs.exchange (0);
    return "vban packets " + juce::String ((juce::int64) z.packets.load()) + " late " + juce::String ((juce::int64) z.late.load())
           + " (max " + juce::String (mx / 1000.0, 1) + " ms) drops " + juce::String ((juce::int64) z.droppedFrames.load())
           + " frames stalls " + juce::String ((juce::int64) z.stalls.load()) + " nudges " + juce::String ((juce::int64) z.nudges.load());
}
inline const char* modeName (int m) { static const char* n[3] = { "OFF", "OUTPUTS 8CH", "TRACKS 16X2" }; return n[m < 0 || m > 2 ? 0 : m]; }
// this machine's IPv4 address on the wired port (eth0 on the unit, else the first non-loopback one), "" = none
inline juce::String localAddress()
{
    juce::String any;
    ifaddrs* list = nullptr;
    if (getifaddrs (&list) != 0) return {};
    for (auto* a = list; a != nullptr; a = a->ifa_next)
    {
        if (a->ifa_addr == nullptr || a->ifa_addr->sa_family != AF_INET || (a->ifa_flags & IFF_LOOPBACK)) continue;
        char b[INET_ADDRSTRLEN] {};
        inet_ntop (AF_INET, &reinterpret_cast<sockaddr_in*> (a->ifa_addr)->sin_addr, b, sizeof b);
        if (juce::String (a->ifa_name) == "eth0") { freeifaddrs (list); return b; }
        if (any.isEmpty()) any = b;
    }
    freeifaddrs (list);
    return any;
}

// the wired port's subnet broadcast (192.168.0.255 for 192.168.0.x/24), "" = none. The unit has no default route,
// so 255.255.255.255 (and multicast without IP_MULTICAST_IF) cannot be sent there: the subnet's own broadcast can.
inline juce::String subnetBroadcast()
{
    juce::String any;
    ifaddrs* list = nullptr;
    if (getifaddrs (&list) != 0) return {};
    for (auto* a = list; a != nullptr; a = a->ifa_next)
    {
        if (a->ifa_addr == nullptr || a->ifa_netmask == nullptr || a->ifa_addr->sa_family != AF_INET || (a->ifa_flags & IFF_LOOPBACK)) continue;
        in_addr b;
        b.s_addr = reinterpret_cast<sockaddr_in*> (a->ifa_addr)->sin_addr.s_addr | ~reinterpret_cast<sockaddr_in*> (a->ifa_netmask)->sin_addr.s_addr;
        char t[INET_ADDRSTRLEN] {};
        inet_ntop (AF_INET, &b, t, sizeof t);
        if (juce::String (a->ifa_name) == "eth0") { freeifaddrs (list); return t; }
        if (any.isEmpty()) any = t;
    }
    freeifaddrs (list);
    return any;
}

class Tap final : private juce::Thread
{
public:
    enum Protocol { Vban = 0, Rtp = 1 };
    // The first packet number of a new Tap, every stream the same one (the receivers line the tracks up by it). It never starts over: a receiver takes a
    // lower number than the last for an old packet, and the EMBERLINE driver then dropped everything until the count had passed the last session's
    // (user 2026-12-24: no sound after a restart until the driver was loaded again; 3 minutes after 3 minutes, hours after hours). 1000 a second of the
    // clock is more than the 919 packets a second a stream sends, so the next session is always ahead; a clock set back in between: past the last Tap.
    static uint32_t firstFrame()
    {
        if (testFirst() >= 0) return (uint32_t) testFirst();
        const uint32_t c = (uint32_t) (juce::Time::currentTimeMillis() & 0xffffffff), last = highFrame().load();
        return last != 0 && (int32_t) (c - last) <= 0 ? last + 64 : c;
    }
    static std::atomic<uint32_t>& highFrame() { static std::atomic<uint32_t> f { 0 }; return f; }
    static std::atomic<juce::int64>& testFirst() { static std::atomic<juce::int64> f { -1 }; return f; }
    Tap (int mode, const juce::String& target, int port = kPort, int protocol = Vban)
        : juce::Thread ("sp16 vban"), host (target), udpPort (protocol == Rtp && port == kPort ? aes67::kRtpPort : port), rtp (protocol == Rtp)
    {
        if (mode == Outputs) add ("SP16-OUTS", 8);
        else
        {
            add ("SP16-MASTER", 2);
            add ("SP16-T01-04", 8); add ("SP16-T05-08", 8); add ("SP16-T09-12", 8); add ("SP16-T13-16", 8);
            add ("SP16-BUSES", 6);                                        // [netbus] FX return, phones, input
        }
        tracksMode = mode == Tracks;
        socket = std::make_unique<juce::DatagramSocket> (true);           // broadcast allowed
        if (rtp)
        {   // [aes67] multicast groups by this unit's address (two SP-16s do not collide), or unicast to a target
            local = localAddress();
            const int last = local.fromLastOccurrenceOf (".", false, false).getIntValue() & 255;
            const bool unicast = host != "255.255.255.255";
            auto r = juce::Random::getSystemRandom();
            for (int i = 0; i < nst; ++i)
            {
                st[i].nbs = aes67::kSamples;
                st[i].ssrc = (uint32_t) r.nextInt() | 1u;
                st[i].group = unicast ? host : "239.69." + juce::String (last) + "." + juce::String (i + 1);
            }
        }
        dest = host;
        startThread();
        logLine (juce::String (rtp ? "aes67: RTP " : "vban: sending ") + (mode == Outputs ? "OUTPUTS (SP16-OUTS, 8 ch)" : "TRACKS (SP16-MASTER + 4 x 8 ch + SP16-BUSES 6 ch)")
                 + " to " + (rtp ? st[0].group + (nst > 1 ? " .." : "") : host) + ":" + juce::String (udpPort) + ", 44.1 kHz 24-bit");
    }
    ~Tap() override { open.store (false); stopThread (2000); }

    // audio thread: a track's piece of the block (post volume / pan / mute gain); L == nullptr = silence
    static constexpr int kBlock = 512;
    void trackPiece (int t, int at, const float* L, const float* R, int n, float g)
    {
        if (! tracksMode || t < 0 || t > 15 || at + n > kBlock) return;
        if (asleep.load (std::memory_order_relaxed))                             // [vbanidle] only listen for sound
        {
            if (L != nullptr && R != nullptr && g > 0.0f && loud (L, R, n, kWake / g)) wakeReq.store (true, std::memory_order_relaxed);
            return;
        }
        float* l = tb[t][0] + at; float* r = tb[t][1] + at;                          // [opt] no test per sample
        if (L == nullptr && R == nullptr)
        {   // [optaudio] only what was written since the last clearing (a track that is silent block after block: nothing)
            if (at == 0) { if (tbEnd[t] > 0) { std::memset (tb[t][0], 0, sizeof (float) * (size_t) tbEnd[t]); std::memset (tb[t][1], 0, sizeof (float) * (size_t) tbEnd[t]); tbEnd[t] = 0; } }
            else if (at < tbEnd[t]) { std::memset (l, 0, sizeof (float) * (size_t) n); std::memset (r, 0, sizeof (float) * (size_t) n); }
            return;
        }
        tbEnd[t] = juce::jmax (tbEnd[t], at + n);
        if (L == nullptr) std::memset (l, 0, sizeof (float) * (size_t) n); else simd::scaleTo (l, L, g, n);
        if (R == nullptr) std::memset (r, 0, sizeof (float) * (size_t) n); else simd::scaleTo (r, R, g, n);
    }
    // audio thread, after the block: the master (MAIN L / R) and OUT 3-8 (outs[0..5]). [dsfline] deferMaster: the
    // tracks go now, stream 0 (SP16-MASTER, or all of SP16-OUTS) is left to pushMaster for the same frames; returns
    // true when that push is owed (false: closed or asleep, nothing to send)
    bool pushBlock (const float* L, const float* R, const float* const* outs, int nOuts, int n, bool deferMaster = false)
    {
        blockLive = false;                                                       // [netbus] pushBuses follows this block
        if (! open.load (std::memory_order_relaxed)) { earlyN = 0; return false; }
        n = juce::jmin (n, kBlock);
        if (earlyN == 0 && asleep.load (std::memory_order_relaxed))              // [vbanidle] wake on sound
        {
            bool w = wakeReq.load (std::memory_order_relaxed) || loud (L, R, n, kWake);
            for (int c = 0; c < nOuts && ! w && ! tracksMode; ++c) w = loud (outs[c], outs[c], n, kWake);
            wakeReq.store (false, std::memory_order_relaxed);
            if (! w) return false;
            for (int t = 0; t < 16; ++t) { std::memset (tb[t][0], 0, sizeof tb[t][0]); std::memset (tb[t][1], 0, sizeof tb[t][1]); tbEnd[t] = 0; }   // skipped this block
            asleep.store (false, std::memory_order_relaxed);
        }
        const float* ch[8];
        if (! tracksMode)
        {
            if (deferMaster) return true;
            ch[0] = L; ch[1] = R;
            for (int c = 0; c < 6; ++c) ch[2 + c] = c < nOuts ? outs[c] : zeros;
            push (0, ch, n);
            return false;
        }
        ch[0] = L; ch[1] = R;
        if (! deferMaster) push (0, ch, n, simd::zero (L, R, n));
        blockLive = true;
        if (earlyN == n) earlyN = 0;                                             // [optaudio] they went ahead (pushTracks)
        else pushTrackStreams (n);
        return deferMaster;
    }
    // [optaudio] trackPiece (every track, at, nullptr, nullptr, n): nothing at all while no track sounded
    void noPieces (int at, int n)
    {
        if (! tracksMode || asleep.load (std::memory_order_relaxed)) return;
        int any = 0; for (int e : tbEnd) any |= e;
        if (any != 0) for (int t = 0; t < 16; ++t) trackPiece (t, at, nullptr, nullptr, n, 0.0f);
    }
    // [optaudio] the four track streams of a block of n frames ahead of its pushBlock, on whatever core (Engine's mix jobs): every
    // trackPiece of the block is in. Nothing is sent early when the sender sleeps or is closed: pushBlock decides then.
    void pushTracks (int n)
    {
        if (! tracksMode || n > kBlock || ! open.load (std::memory_order_relaxed) || asleep.load (std::memory_order_relaxed)) return;
        pushTrackStreams (n); earlyN = n;
    }
    // [dsfline] audio thread: stream 0 for the frames a deferMaster pushBlock left (Engine::aux, after the analog filter)
    void pushMaster (const float* L, const float* R, const float* const* outs, int nOuts, int n)
    {
        if (! open.load (std::memory_order_relaxed)) return;
        n = juce::jmin (n, kBlock);
        const float* ch[8] = { L, R };
        if (! tracksMode) for (int c = 0; c < 6; ++c) ch[2 + c] = c < nOuts ? outs[c] : zeros;
        push (0, ch, n, tracksMode && simd::zero (L, R, n));
    }
    // [netbus] audio thread, after pushBlock for the same frames (Engine::aux): FX return, PHONES, INPUT (nullptr =
    // silence). Pushed only when pushBlock pushed this block, so every stream keeps the same sample count (aligned).
    void pushBuses (const float* fxL, const float* fxR, const float* phL, const float* phR, const float* inL, const float* inR, int n)
    {
        if (! tracksMode || ! blockLive) return;
        blockLive = false;
        n = juce::jmin (n, kBlock);
        const float* ch[6] = { fxL != nullptr ? fxL : zeros, fxR != nullptr ? fxR : zeros, phL != nullptr ? phL : zeros,
                               phR != nullptr ? phR : zeros, inL != nullptr ? inL : zeros, inR != nullptr ? inR : zeros };
        bool still = true;
        for (int c = 0; c < 6 && still; ++c) still = ch[c] == zeros || simd::zero (ch[c], n);
        push (5, ch, n, still);
    }
    // [netpace] frames lost to a full FIFO: the worst stream (each stream counts its own; all get the same frames)
    juce::int64 droppedFrames() const { juce::int64 m = 0; for (int i = 0; i < nst; ++i) m = juce::jmax (m, (juce::int64) st[i].dropped.load (std::memory_order_relaxed)); return m; }
    juce::int64 lateSends() const { return lateN.load(); }
    // [vbanidle] SLEEP WHEN SILENT (user 2026-12-14): no packets after `secs` below -70 dBFS on every stream (0 = never);
    // the first block with sound wakes it (the audio thread checks only levels while asleep: no copies, no packets)
    void setIdleSeconds (double secs) { idleSec.store (secs); }
    bool sleeping() const { return asleep.load(); }
    static constexpr float kWake = 3.16e-4f;                                     // -70 dBFS
    juce::int64 packetsSent() const { return sent.load(); }
    // [vbantwice] SEND TWICE: every VBAN packet goes out again kTwiceDelay packets (~17 ms at 48 samples) later, so a
    // Wi-Fi drop (usually a short burst) is covered by the second copy. Only for one receiver that drops duplicates by
    // frame counter (EMBERLINE for Android): not for ALL, AES67, the desktop Bridge or Voicemeeter (they would play the
    // copy too). Doubles the network traffic. Call before audio flows (applyVban).
    bool sendsTwice() const { return twice; }
    void setTwice (bool on) { twice = on && ! rtp && host != "255.255.255.255"; if (twice) logLine ("vban: send twice (Wi-Fi phone)"); }
    int streams() const { return nst; }

private:
    static constexpr int kCap = 8192;
    // [optaudio] juce::AbstractFifo's calls for one writer and one reader: each side reads its own index plainly, so a push costs
    // two barriers instead of five (6 streams a block)
    class Fifo
    {
    public:
        explicit Fifo (int size) : cap (size) {}
        int getNumReady() const { const int s = from.load (std::memory_order_relaxed), e = to.load (std::memory_order_acquire); return e >= s ? e - s : cap - (s - e); }   // reader
        void prepareToWrite (int n, int& a, int& as, int& b, int& bs) const
        {
            const int s = from.load (std::memory_order_acquire), e = to.load (std::memory_order_relaxed);
            n = std::min (n, (e >= s ? cap - (e - s) : s - e) - 1);
            split (n, e, a, as, b, bs);
        }
        void finishedWrite (int n) { to.store (wrap (to.load (std::memory_order_relaxed) + n), std::memory_order_release); }
        void prepareToRead (int n, int& a, int& as, int& b, int& bs) const { n = std::min (n, getNumReady()); split (n, from.load (std::memory_order_relaxed), a, as, b, bs); }
        void finishedRead (int n) { from.store (wrap (from.load (std::memory_order_relaxed) + n), std::memory_order_release); }
    private:
        int wrap (int i) const { return i >= cap ? i - cap : i; }
        void split (int n, int at, int& a, int& as, int& b, int& bs) const
        {
            if (n <= 0) { a = as = b = bs = 0; return; }
            a = at; as = std::min (cap - at, n); b = 0; bs = n - as;
        }
        const int cap;
        std::atomic<int> from { 0 }; char apart[60] {}; std::atomic<int> to { 0 };
    };
    struct Stream
    {
        char name[17] {};
        int ch = 0, nbs = 0;
        uint32_t frame = 0;
        uint32_t ssrc = 0, ts = 0;                    // [aes67]
        juce::int64 sentSamples = 0;
        uint16_t seq = 0;
        juce::String group;
        sockaddr_in to {}; bool toOk = false;         // [netopt] sender thread: the prepared address (route())
        alignas (16) uint8_t pkt[kHeader + kMaxData] {};   // [netopt] kept from packet to packet: silence is already in place
        bool pktZero = false;                         // pkt's samples are all 0
        std::vector<uint8_t> hist;                    // [vbantwice] the last kTwiceDelay packets (slot = frame % kTwiceDelay)
        int histLen[16] {};
        std::vector<float> buf;                       // interleaved ([opt] planar was tried: the sender's strided reads cost more)
        std::unique_ptr<Fifo> fifo;
        std::atomic<int64_t> dropped { 0 };          // [netpace] frames (audio thread adds, sender reads)
        // [optaudio] SILENCE: `pushed` counts the frames written into the FIFO; soundEnd = its value after the last piece
        // that was not all zeros. The sender may keep its own count of frames read: a packet starting at frame r is exact
        // silence when (int32_t) (soundEnd - r) <= 0 (written before finishedWrite, so what the FIFO shows is covered)
        std::atomic<uint32_t> soundEnd { 0 };
        uint32_t pushed = 0;                         // audio thread
        int clear = kCap;                            // audio thread: the last `clear` frames written are zeros (kCap = the whole ring)
    };
    static constexpr int kTwiceDelay = 16;             // [vbantwice] packets between a packet and its copy
    bool twice = false;
    netpace::Pacer pace;                               // [netpace] sender thread: the one send schedule ([oneclock])
    std::atomic<int> maxPush { 0 };                    // [netpace] the largest piece the audio thread pushed (lag)
    std::atomic<juce::int64> lateN { 0 };
    Stream st[6];
    int nst = 0;
    const uint32_t frame0 = firstFrame();
    bool tracksMode = false;
    juce::String host;
    int udpPort;
    std::unique_ptr<juce::DatagramSocket> socket;
    std::atomic<bool> open { true };
    std::atomic<juce::int64> sent { 0 };
    std::atomic<double> idleSec { 0.0 };                                         // [vbanidle]
    std::atomic<bool> asleep { false };
    std::atomic<bool> wakeReq { false };                                         // audio cores ([optaudio] the tracks' copies are made on all of them)
    int earlyN = 0;                                                              // [optaudio] frames pushTracks pushed for the coming pushBlock
    void pushTrackStreams (int n)
    {
        const float* ch[8];
        for (int s = 0; s < 4; ++s)
        {
            int used = 0;
            for (int k = 0; k < 4; ++k) { ch[2 * k] = tb[s * 4 + k][0]; ch[2 * k + 1] = tb[s * 4 + k][1]; used += tbEnd[s * 4 + k]; }
            push (1 + s, ch, n, used == 0);
        }
    }
    bool blockLive = false;                                                      // [netbus] audio thread only
    double lastLoud = -1.0;                                                      // sender thread
    bool wasAsleep = false;
    static bool loud (const float* L, const float* R, int n, float thr)
    {
        for (int i = 0; i < n; ++i) if (L[i] > thr || L[i] < -thr || R[i] > thr || R[i] < -thr) return true;
        return false;
    }
    const bool rtp = false;
    juce::String local;
    double lastSap = -1e9;
    float tb[16][2][kBlock] {};
    int tbEnd[16] {};                                                            // [optaudio] frames of tb[t] that may not be zero (0 = silent)
    float zeros[kBlock] {};

    void add (const char* name, int ch)
    {
        auto& s = st[nst++];
        std::snprintf (s.name, sizeof s.name, "%s", name);
        s.ch = ch; s.nbs = samplesPerPacket (ch); s.frame = frame0;
        s.hist.resize ((size_t) kTwiceDelay * (size_t) (kHeader + kMaxData));
        s.buf.resize ((size_t) kCap * (size_t) ch);
        s.fifo = std::make_unique<Fifo> (kCap);
    }
    void push (int i, const float* const* ch, int n, bool still = false)   // audio thread; [optaudio] still: every sample is 0
    {
       #ifdef VBAN_TEST_PUSH
        VBAN_TEST_PUSH (i, ch, st[i].ch, n);                                      // tools/engine_bench.cpp: what each stream was given
       #endif
        auto& s = st[i];
        int a, as, b, bs;
        s.fifo->prepareToWrite (n, a, as, b, bs);
        if (as + bs < n) { s.dropped.fetch_add (n, std::memory_order_relaxed); return; }   // [netpace] frames, per stream
        if (n > maxPush.load (std::memory_order_relaxed)) maxPush.store (n, std::memory_order_relaxed);
        const int nc = s.ch;
        s.pushed += (uint32_t) n;
        if (still && s.clear >= kCap) { s.fifo->finishedWrite (n); return; }   // [optaudio] zeros over zeros: 8 KB of cache a block saved
        if (still)
        {
            std::memset (s.buf.data() + (size_t) a * (size_t) nc, 0, sizeof (float) * (size_t) (as * nc));
            if (bs > 0) std::memset (s.buf.data() + (size_t) b * (size_t) nc, 0, sizeof (float) * (size_t) (bs * nc));
            s.clear += n;
            s.fifo->finishedWrite (n);
            return;
        }
        s.clear = 0;
        s.soundEnd.store (s.pushed, std::memory_order_relaxed);
        int k = 0;
        for (int part = 0; part < 2; ++part)                // [opt] sample-major: writes in order, the nc sources read in order
        {
            const int at = part ? b : a, len = part ? bs : as;
            float* d = s.buf.data() + (size_t) at * (size_t) nc;
            if (nc == 8)
                for (int j = k; j < k + len; ++j, d += 8)
                { d[0] = ch[0][j]; d[1] = ch[1][j]; d[2] = ch[2][j]; d[3] = ch[3][j]; d[4] = ch[4][j]; d[5] = ch[5][j]; d[6] = ch[6][j]; d[7] = ch[7][j]; }
            else
                for (int j = k; j < k + len; ++j)
                    for (int c = 0; c < nc; ++c) *d++ = ch[c][j];
            k += len;
        }
        s.fifo->finishedWrite (n);
    }
    // [netpace] CLOCK_MONOTONIC seconds and an absolute sleep to a due time (the unit: hrtimer, both kernels; the Mac
    // has no clock_nanosleep: a relative nanosleep)
    static double monoNow() { timespec t; clock_gettime (CLOCK_MONOTONIC, &t); return (double) t.tv_sec + (double) t.tv_nsec * 1e-9; }
    static void sleepUntil (double t)
    {
       #ifdef __linux__
        timespec ts; ts.tv_sec = (time_t) t; ts.tv_nsec = (long) ((t - (double) ts.tv_sec) * 1e9);
        if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
        while (clock_nanosleep (CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, nullptr) == EINTR) {}
       #else
        const double d = t - monoNow();
        if (d <= 0.0) return;
        timespec ts; ts.tv_sec = (time_t) d; ts.tv_nsec = (long) ((d - (double) ts.tv_sec) * 1e9);
        nanosleep (&ts, nullptr);
       #endif
    }
    // one packet of stream i out (the FIFO holds >= nbs)
    void sendPacket (int i, double now)
    {
        auto& s = st[i];
        uint8_t* const pkt = s.pkt;
        int a, as, b, bs;
        s.fifo->prepareToRead (s.nbs, a, as, b, bs);
        const int hdr = rtp ? aes67::kRtpHeader : kHeader;
        if (rtp) { aes67::rtpHeader (pkt, s.seq++, s.ts, s.ssrc); s.ts += (uint32_t) s.nbs; }
        else header (pkt, s.nbs, s.ch, s.name, s.frame++), highFrame().store (s.frame, std::memory_order_relaxed);
        // [netopt] the FIFO is interleaved: at most two straight runs. Silence (a stopped unit, tracks that rest) is a
        // packet like any other (receivers count frames: a missing one is a lost packet), but its samples cost nothing
        uint8_t* p = pkt + hdr;
        const float* const va = s.buf.data() + (size_t) a * (size_t) s.ch;
        const float* const vb = s.buf.data() + (size_t) b * (size_t) s.ch;
        const int na = as * s.ch, nb = bs * s.ch;
        if (netpack::silent (va, na) && netpack::silent (vb, nb))
        {
            if (! s.pktZero) { std::memset (p, 0, (size_t) (na + nb) * 3); s.pktZero = true; }
        }
        else
        {
            s.pktZero = false;
            if (idleSec.load (std::memory_order_relaxed) > 0.0 && (netpack::beyond (va, na, kWake) || netpack::beyond (vb, nb, kWake)))
                lastLoud = now;                                                       // [vbanidle] sound in this packet
            if (rtp) { netpack::pack24<true> (p, va, na);  netpack::pack24<true> (p + na * 3, vb, nb); }
            else     { netpack::pack24<false> (p, va, na); netpack::pack24<false> (p + na * 3, vb, nb); }
        }
        s.fifo->finishedRead (as + bs);
        const int len = hdr + s.nbs * s.ch * 3;
        transmit (s, pkt, len);
        sent.fetch_add (1, std::memory_order_relaxed);
        if (twice)
        {   // [vbantwice] the packet from kTwiceDelay ago goes out again, then this one takes its slot
            const int slot = (int) ((s.frame - 1) % (uint32_t) kTwiceDelay);
            uint8_t* h = s.hist.data() + (size_t) slot * (size_t) (kHeader + kMaxData);
            if (s.histLen[slot] > 0) transmit (s, h, s.histLen[slot]);
            std::memcpy (h, pkt, (size_t) len); s.histLen[slot] = len;
        }
        s.sentSamples += s.nbs;
    }
    // [netopt] one datagram to the stream's address. VBAN goes to one receiver (or the subnet's broadcast): the socket
    // is connected to it (route()), so the kernel keeps the route and the ARP entry instead of looking both up for each
    // of 5500 packets a second. A connected socket also reports the receiver's "nobody listens on this port" (ICMP) as an
    // error of the NEXT send, which then sends nothing: it is sent again at once. AES67 has a group per stream: sendto.
    void transmit (const Stream& s, const uint8_t* data, int len)
    {
        const int fd = socket->getRawSocketHandle();
        for (int tries = 0; ; ++tries)
        {
            ssize_t r;
            if (connected)    r = ::send (fd, data, (size_t) len, 0);
            else if (s.toOk)  r = ::sendto (fd, data, (size_t) len, 0, reinterpret_cast<const sockaddr*> (&s.to), sizeof s.to);
            else              r = socket->write (rtp ? s.group : dest, udpPort, data, len);       // a name, not an address
            if (r >= 0) return;
            if (! connected || tries >= 2 || errno == ENETUNREACH || errno == ENETDOWN) { writeFailed(); return; }
        }
    }
    bool connected = false;                            // sender thread
    // the streams' prepared addresses, and the socket connected to the one receiver (its own address is taken from the
    // port's at this moment: called again whenever either changes)
    void prepareAddresses()
    {
        for (int i = 0; i < nst; ++i)
        {
            auto& s = st[i];
            s.to = {}; s.to.sin_family = AF_INET; s.to.sin_port = htons ((uint16_t) udpPort);
            s.toOk = inet_pton (AF_INET, (rtp ? s.group : dest).toRawUTF8(), &s.to.sin_addr) == 1;
        }
        const int fd = socket->getRawSocketHandle();
        if (connected) { sockaddr none {}; none.sa_family = AF_UNSPEC; ::connect (fd, &none, sizeof none); connected = false; }
        if (! rtp && st[0].toOk) connected = ::connect (fd, reinterpret_cast<const sockaddr*> (&st[0].to), sizeof st[0].to) == 0;
    }
    // [netpace] counters -> the session, and a timestamped line per burst of trouble (late sends, FIFO drops, audio
    // stalls), at most one per 10 s (src/xrunlog.h), ~10 times a second
    xl_burst_t trouble {};
    double lastLook = -1.0;
    juce::int64 dropSeen = 0, stallSeen = 0, nudgeSeen = 0;
    int fillMax = 0;
    void lookAtTrouble (double now)
    {
        if (now - lastLook < 0.1) return;
        lastLook = now;
        auto& z = session();
        const juce::int64 d = droppedFrames();
        if (d > dropSeen) { z.droppedFrames.fetch_add (d - dropSeen); dropSeen = d; }
        if (pace.reanchors > stallSeen) { z.stalls.fetch_add (pace.reanchors - stallSeen); stallSeen = pace.reanchors; }
        if (const juce::int64 nu = pace.nudgesLater + pace.nudgesEarlier; nu > nudgeSeen) { z.nudges.fetch_add (nu - nudgeSeen); nudgeSeen = nu; }
        const double lm = pace.takeLateMax();
        if (lm > 0.0)
        {
            const int us = (int) (lm * 1000.0);
            if (us > z.lateMaxUs.load()) z.lateMaxUs.store (us);
            if (us > z.lateWorstUs.load()) z.lateWorstUs.store (us);
        }
        const long tot[XL_NCOUNT] = { (long) pace.late, (long) d, (long) pace.reanchors };
        xl_burst_out_t o;
        if (xl_burst_feed (&trouble, now, tot, lm * 1000.0, 100.0 * fillMax / kCap, &o))
        {
            char stamp[64];
            xl_stamp (stamp, (int) sizeof stamp, o.t_start);
            logLine ("[netpace] vban: trouble at " + juce::String (stamp) + " for " + juce::String (o.len_s, 1) + " s: late sends "
                     + juce::String ((juce::int64) o.n[0]) + " (total " + juce::String ((juce::int64) o.total[0]) + ", worst "
                     + juce::String (o.worst_us / 1000.0, 1) + " ms), FIFO drops " + juce::String ((juce::int64) o.n[1]) + " frames (total "
                     + juce::String ((juce::int64) o.total[1]) + "), audio stalls " + juce::String ((juce::int64) o.n[2]) + " (total "
                     + juce::String ((juce::int64) o.total[2]) + "); FIFO fill max " + juce::String (o.load_max, 0) + " %");
        }
        fillMax = 0;
    }
    void run() override
    {
        thread_role ("netaudio");
        xl_burst_init (&trouble, 2.0, 10.0, 10.0);
        double shortSince = -1.0;
        prepareAddresses();
        while (! threadShouldExit())
        {
            const double now = monoNow();
            {   // [vbanidle]
                const bool zz = asleep.load (std::memory_order_relaxed);
                if (lastLoud < 0.0) lastLoud = now;
                if (wasAsleep && ! zz) { lastLoud = now; logLine ("vban: sound again: sending"); }
                wasAsleep = zz;
                const double idle = idleSec.load (std::memory_order_relaxed);
                if (! zz && idle > 0.0 && now - lastLoud > idle)
                {
                    asleep.store (true, std::memory_order_relaxed);
                    wasAsleep = true;
                    logLine ("vban: silent for " + juce::String ((int) (idle / 60.0 + 0.5)) + " min: sleeping (no packets until sound)");
                }
                if (asleep.load (std::memory_order_relaxed))
                {
                    for (int i = 0; i < nst; ++i) { auto& s = st[i]; s.fifo->finishedRead (s.fifo->getNumReady()); s.sentSamples = 0; std::fill (std::begin (s.histLen), std::end (s.histLen), 0); }
                    pace.reset();
                    route (now);
                    wait (20);
                    continue;
                }
            }
            // [netpace] the schedule (NetPace.h): stream 0 (SP16-MASTER / SP16-OUTS) drives it; every stream sends
            // the packets that are due by its own sample count, so all carry the same samples at the same time
            // ([oneclock]); the master goes first in each turn. Overdue packets (a late wake) all go now.
            pace.seenBlock (maxPush.load (std::memory_order_relaxed));
            for (;;)
            {
                const int r0 = st[0].fifo->getNumReady();
                if (r0 > fillMax) fillMax = r0;
                if (! pace.poll (now, r0)) break;
                sendPacket (0, now);
                pace.sentOne();
                session().packets.fetch_add (1, std::memory_order_relaxed);
                for (int i = 1; i < nst; ++i)
                    while (pace.due (now, st[i].sentSamples) && st[i].sentSamples < st[0].sentSamples + st[i].nbs
                           && st[i].fifo->getNumReady() >= st[i].nbs)
                        sendPacket (i, now);
            }
            for (int i = 1; i < nst; ++i)                     // a stream behind stream 0 (its samples came late)
                while (pace.due (now, st[i].sentSamples) && st[i].fifo->getNumReady() >= st[i].nbs)
                    sendPacket (i, now);
            if (pace.late != lateN.load (std::memory_order_relaxed))
            {
                session().late.fetch_add (pace.late - lateN.load (std::memory_order_relaxed));
                lateN.store (pace.late);
            }
            lookAtTrouble (now);
            if (rtp) announce (now);
            route (now);
            // sleep to the next due time; waiting for late audio: 0.3 ms looks, 2 ms after 20 ms of none (stopped)
            double wake = pace.wakeAt (now);
            if (! pace.started || pace.shortNow) { if (shortSince < 0.0) shortSince = now; if (now - shortSince > 0.02) wake = now + 0.002; }
            else shortSince = -1.0;
            if (wake > now + 0.02) wake = now + 0.02;          // threadShouldExit is seen within 20 ms
            sleepUntil (wake);
        }
    }
    // where packets go, rechecked every 2 s (the address can arrive later by DHCP): broadcast = the subnet's own
    // broadcast; multicast leaves by the wired port (IP_MULTICAST_IF), TTL 16
    juce::String dest, ifAddr;
    double lastRoute = -1e9;
    int fails = 0;
    void route (double now)
    {
        if (now - lastRoute < 2.0) return;
        lastRoute = now;
        juce::String d = host;
        if (host == "255.255.255.255") { const auto b = subnetBroadcast(); if (b.isNotEmpty()) d = b; }
        const auto me = localAddress();
        if (d != dest || me != ifAddr)
        {
            dest = d; ifAddr = me;
            if (me.isNotEmpty())
            {
                in_addr ia; inet_pton (AF_INET, me.toRawUTF8(), &ia);
                const int fd = socket->getRawSocketHandle();
                setsockopt (fd, IPPROTO_IP, IP_MULTICAST_IF, &ia, sizeof ia);
                const unsigned char ttl = 16; setsockopt (fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof ttl);
                local = me;
            }
            prepareAddresses();
            logLine ("vban: route: " + (rtp ? juce::String ("multicast via ") + (me.isEmpty() ? "default" : me) : "to " + dest) + ", from " + me);
        }
        else if (! rtp && ! connected) prepareAddresses();                       // the port had no route yet
    }
    void writeFailed()
    {
        if (fails++ % 20000 == 0) logLine ("vban: send failed (" + juce::String (std::strerror (errno)) + "), " + juce::String (fails) + " so far");
    }
    // [aes67] SAP: every stream's SDP every 30 s (and at once)
    void announce (double now)
    {
        if (now - lastSap < 30.0) return;
        lastSap = now;
        const auto from = (local.isEmpty() ? juce::String ("0.0.0.0") : local).toStdString();
        for (int i = 0; i < nst; ++i)
        {
            const auto& s = st[i];
            const auto text = aes67::sdp (s.name, s.ssrc, from, s.group.toStdString(), udpPort, s.ch, 44100);
            const auto pk = aes67::sap ((uint16_t) (s.ssrc & 0xffff), from, text);
            if (socket->write ("239.255.255.255", aes67::kSapPort, pk.data(), (int) pk.size()) < 0) writeFailed();
        }
    }
};
}
