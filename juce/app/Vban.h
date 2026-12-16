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
#include "Log.h"
#include <ifaddrs.h>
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
// 1.5 M a second in TRACKS mode; at most 1 LSB apart, only on exact halves)
inline int32_t to24 (float v)
{
    v = v > 1.0f ? 1.0f : v < -1.0f ? -1.0f : v;
    const float y = v * 8388607.0f;
    return (int32_t) (y + (y < 0.0f ? -0.5f : 0.5f));
}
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

// the wired port's subnet broadcast (192.168.0.255 for 192.168.0.30/24), "" = none. The unit has no default route,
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
            if (L != nullptr && R != nullptr && g > 0.0f && loud (L, R, n, kWake / g)) wakeReq = true;
            return;
        }
        float* l = tb[t][0] + at; float* r = tb[t][1] + at;                          // [opt] no test per sample
        if (L == nullptr) std::memset (l, 0, sizeof (float) * (size_t) n); else for (int i = 0; i < n; ++i) l[i] = L[i] * g;
        if (R == nullptr) std::memset (r, 0, sizeof (float) * (size_t) n); else for (int i = 0; i < n; ++i) r[i] = R[i] * g;
    }
    // audio thread, after the block: the master (MAIN L / R) and OUT 3-8 (outs[0..5])
    void pushBlock (const float* L, const float* R, const float* const* outs, int nOuts, int n)
    {
        blockLive = false;                                                       // [netbus] pushBuses follows this block
        if (! open.load (std::memory_order_relaxed)) return;
        n = juce::jmin (n, kBlock);
        if (asleep.load (std::memory_order_relaxed))                             // [vbanidle] wake on sound
        {
            bool w = wakeReq || loud (L, R, n, kWake);
            for (int c = 0; c < nOuts && ! w && ! tracksMode; ++c) w = loud (outs[c], outs[c], n, kWake);
            wakeReq = false;
            if (! w) return;
            for (auto& tr : tb) { std::memset (tr[0], 0, sizeof tr[0]); std::memset (tr[1], 0, sizeof tr[1]); }   // skipped this block
            asleep.store (false, std::memory_order_relaxed);
        }
        const float* ch[8];
        if (! tracksMode)
        {
            ch[0] = L; ch[1] = R;
            for (int c = 0; c < 6; ++c) ch[2 + c] = c < nOuts ? outs[c] : zeros;
            push (0, ch, n);
            return;
        }
        ch[0] = L; ch[1] = R;
        push (0, ch, n);
        blockLive = true;
        for (int s = 0; s < 4; ++s)
        {
            for (int k = 0; k < 4; ++k) { ch[2 * k] = tb[s * 4 + k][0]; ch[2 * k + 1] = tb[s * 4 + k][1]; }
            push (1 + s, ch, n);
        }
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
        push (5, ch, n);
    }
    std::atomic<int> dropped { 0 };
    // [vbanidle] SLEEP WHEN SILENT (user 2026-12-14): no packets after `secs` below -70 dBFS on every stream (0 = never);
    // the first block with sound wakes it (the audio thread checks only levels while asleep: no copies, no packets)
    void setIdleSeconds (double secs) { idleSec.store (secs); }
    bool sleeping() const { return asleep.load(); }
    static constexpr float kWake = 3.16e-4f;                                     // -70 dBFS
    juce::int64 packetsSent() const { return sent.load(); }
    int streams() const { return nst; }

private:
    struct Stream
    {
        char name[17] {};
        int ch = 0, nbs = 0;
        uint32_t frame = 0;
        uint32_t ssrc = 0, ts = 0;                    // [aes67]
        double t0 = -1.0;                             // pacing: when this stream's clock started (s)
        juce::int64 sentSamples = 0;
        uint16_t seq = 0;
        juce::String group;
        std::vector<float> buf;                       // interleaved ([opt] planar was tried: the sender's strided reads cost more)
        std::unique_ptr<juce::AbstractFifo> fifo;
    };
    static constexpr int kCap = 8192;
    double clockT0 = -1.0;                             // [oneclock] sender thread: when the shared send clock started (s)
    static constexpr double kLead = 96.0;              // pacing: samples sent ahead of the clock (~2 ms)                  // frames per stream (~186 ms)
    Stream st[6];
    int nst = 0;
    bool tracksMode = false;
    juce::String host;
    int udpPort;
    std::unique_ptr<juce::DatagramSocket> socket;
    std::atomic<bool> open { true };
    std::atomic<juce::int64> sent { 0 };
    std::atomic<double> idleSec { 0.0 };                                         // [vbanidle]
    std::atomic<bool> asleep { false };
    bool wakeReq = false;                                                        // audio thread only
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
    float zeros[kBlock] {};

    void add (const char* name, int ch)
    {
        auto& s = st[nst++];
        std::snprintf (s.name, sizeof s.name, "%s", name);
        s.ch = ch; s.nbs = samplesPerPacket (ch);
        s.buf.resize ((size_t) kCap * (size_t) ch);
        s.fifo = std::make_unique<juce::AbstractFifo> (kCap);
    }
    void push (int i, const float* const* ch, int n)   // audio thread
    {
        auto& s = st[i];
        int a, as, b, bs;
        s.fifo->prepareToWrite (n, a, as, b, bs);
        if (as + bs < n) { dropped.fetch_add (n, std::memory_order_relaxed); return; }
        const int nc = s.ch;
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
    void run() override
    {
        thread_role ("netaudio");
        uint8_t pkt[kHeader + kMaxData];
        while (! threadShouldExit())
        {
            // paced, round robin: each stream sends a packet when its samples are due by the clock (44.1 kHz from when
            // it started, plus a small lead), one packet per stream per turn, so receivers get an even flow instead of
            // a burst of every stream at each audio block (VB-Matrix FAST flagged Overload on the later streams,
            // 2026-12-12). A stream re-anchors its clock when audio runs late, and catches up when audio piles up.
            const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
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
                    for (int i = 0; i < nst; ++i) { auto& s = st[i]; s.fifo->finishedRead (s.fifo->getNumReady()); s.t0 = -1.0; s.sentSamples = 0; }
                    clockT0 = -1.0;
                    route();
                    wait (20);
                    continue;
                }
            }
            for (bool more = true; more && ! threadShouldExit();)
            {
              more = false;
              for (int i = 0; i < nst; ++i)
              {
                auto& s = st[i];
                const int ready = s.fifo->getNumReady();
                if (ready < s.nbs) continue;
                // [oneclock] one send clock for every stream, anchored to the first (the master / OUTS): each stream had
                // its own, and after a late block they re-anchored apart (measured 2026-12-16: the master went out ~8 ms
                // after the tracks, so a receiver aligning them had to hold the tracks 8 ms longer, or the master ran dry).
                // Every stream gets the same samples per block, so the same clock fits all; the master goes first per turn.
                if (clockT0 < 0) clockT0 = now;
                double due = (now - clockT0) * 44100.0 + kLead;
                if (i == 0 && due - (double) s.sentSamples > 2.0 * kBlock) { clockT0 = now - ((double) s.sentSamples - kLead) / 44100.0; due = (double) s.sentSamples + kLead; }   // audio was late
                if ((double) (s.sentSamples + s.nbs) > due && ready < kBlock + 2 * s.nbs) continue;   // not due yet (unless piling up)
                {
                    int a, as, b, bs;
                    s.fifo->prepareToRead (s.nbs, a, as, b, bs);
                    const int hdr = rtp ? aes67::kRtpHeader : kHeader;
                    if (rtp) { aes67::rtpHeader (pkt, s.seq++, s.ts, s.ssrc); s.ts += (uint32_t) s.nbs; }
                    else header (pkt, s.nbs, s.ch, s.name, s.frame++);
                    uint8_t* p = pkt + hdr;
                    for (int part = 0; part < 2; ++part)          // [opt] the FIFO is interleaved: one straight run
                    {
                        const int at = part ? b : a, len = part ? bs : as;
                        const float* v = s.buf.data() + (size_t) at * (size_t) s.ch;   // [opt] the FIFO is interleaved: one straight run
                        const int cnt = len * s.ch;
                        if (idleSec.load (std::memory_order_relaxed) > 0.0)                 // [vbanidle] sound in this packet?
                            for (int k = 0; k < cnt; ++k) if (v[k] > kWake || v[k] < -kWake) { lastLoud = now; break; }
                        if (rtp) for (int k = 0; k < cnt; ++k, p += 3) aes67::putL24 (p, v[k]);
                        else     for (int k = 0; k < cnt; ++k, p += 3) put24 (p, v[k]);
                    }
                    s.fifo->finishedRead (as + bs);
                    if (socket->write (rtp ? s.group : dest, udpPort, pkt, hdr + s.nbs * s.ch * 3) < 0) writeFailed();
                    sent.fetch_add (1, std::memory_order_relaxed);
                    s.sentSamples += s.nbs;
                    more = true;
                }
              }
            }
            if (rtp) announce();
            route();
            wait (1);
        }
    }
    // where packets go, rechecked every 2 s (the address can arrive later by DHCP): broadcast = the subnet's own
    // broadcast; multicast leaves by the wired port (IP_MULTICAST_IF), TTL 16
    juce::String dest, ifAddr;
    double lastRoute = -1e9;
    int fails = 0;
    void route()
    {
        const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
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
            logLine ("vban: route: " + (rtp ? juce::String ("multicast via ") + (me.isEmpty() ? "default" : me) : "to " + dest) + ", from " + me);
        }
    }
    void writeFailed()
    {
        if (fails++ % 20000 == 0) logLine ("vban: send failed (" + juce::String (std::strerror (errno)) + "), " + juce::String (fails) + " so far");
    }
    // [aes67] SAP: every stream's SDP every 30 s (and at once)
    void announce()
    {
        const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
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
