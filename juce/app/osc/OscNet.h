// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [osc] The sockets and the osc thread under osc::Server (POSIX; Linux 3.0 stock, Linux 6.12, macOS for the harness).
//   - UDP 9016 (SPEC 3.1): every packet -> Server::receive on this thread; Server::send -> sendto from this thread.
//   - mDNS (SPEC 3.4): UDP 5353, group 224.0.0.251 joined on every LAN IPv4 interface; two announcements at start
//     (1 s apart, RFC 6762 8.3), answers to queries, goodbye (TTL 0) at stop.
// Idle rule (OPTIMIZATION_NOTES idle CPU): the thread sleeps in poll(). With no client it wakes only for a packet
// (OSC or mDNS traffic on the LAN) and once every 30 s to re-read the interface addresses (a DHCP lease that arrives
// after the start, Wi-Fi joining later); with clients it wakes at their feedback tick (30 Hz default).
// Thread role "osc" (src/threads.h: SCHED_OTHER nice -5 on cores 2-3, never the audio core).
#pragma once
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <thread>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include "OscServer.h"
#include "OscMdns.h"
extern "C" {
#include "../../../src/threads.h"
}

namespace osc
{
inline double monoSec() { return std::chrono::duration<double> (std::chrono::steady_clock::now().time_since_epoch()).count(); }
inline uint64_t ntpTime()
{
    timeval tv {}; ::gettimeofday (&tv, nullptr);
    return (uint64_t) ((uint32_t) tv.tv_sec + 2208988800u) << 32 | (uint64_t) ((double) tv.tv_usec * 4294.967296);
}

class Net
{
public:
    explicit Net (Server& s) : srv (s) {}
    ~Net() { stop(); }
    mdns::Service svc;                                            // filled before start (the address list is ours)
    std::function<void (const char*)> log;                        // a line for the app log (osc thread: keep it rare)
    int port = kInPort;
    bool mdnsOn = true;

    bool start()
    {
        if (fd >= 0) return true;
        fd = ::socket (AF_INET, SOCK_DGRAM, 0);
        if (fd < 0) return false;
        const int one = 1;
        ::setsockopt (fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        sockaddr_in a {};
        a.sin_family = AF_INET; a.sin_port = htons ((uint16_t) port); a.sin_addr.s_addr = htonl (INADDR_ANY);
        if (::bind (fd, (sockaddr*) &a, sizeof a) != 0 || ::pipe (wake) != 0) { ::close (fd); fd = -1; return false; }
        if (mdnsOn) openMdns();
        srv.send = [this] (uint32_t ip, uint16_t p, const uint8_t* d, int n) { sendTo (fd, ip, p, d, n); };
        if (! srv.ntpNow) srv.ntpNow = &ntpTime;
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
        srv.dropAll();
        if (mfd >= 0) { announce (0); ::close (mfd); mfd = -1; }   // goodbye
        ::close (fd); ::close (wake[0]); ::close (wake[1]);
        fd = -1;
        srv.send = nullptr;
    }
    bool running() const { return fd >= 0; }
    bool mdnsRunning() const { return mfd >= 0; }
    // the LAN IPv4 addresses (host order) of this machine, loopback left out
    static int lanAddresses (uint32_t* out, int max)
    {
        ifaddrs* list = nullptr;
        if (::getifaddrs (&list) != 0) return 0;
        int n = 0;
        for (ifaddrs* i = list; i != nullptr && n < max; i = i->ifa_next)
        {
            if (i->ifa_addr == nullptr || i->ifa_addr->sa_family != AF_INET || ! (i->ifa_flags & IFF_UP) || (i->ifa_flags & IFF_LOOPBACK)) continue;
            const uint32_t ip = ntohl (((sockaddr_in*) i->ifa_addr)->sin_addr.s_addr);
            if (Server::lanAddress (ip)) out[n++] = ip;
        }
        ::freeifaddrs (list);
        return n;
    }
private:
    Server& srv;
    int fd = -1, mfd = -1, wake[2] { -1, -1 };
    std::thread thr;
    std::atomic<bool> run { false };
    uint32_t joined[4] {}; int njoined = 0;
    double announceAt[2] { -1.0, -1.0 }, refreshAt = 0.0, lastMulti = -10.0;
    unsigned lastWant = 0;

    static void sendTo (int s, uint32_t ip, uint16_t p, const uint8_t* d, int n)
    {
        if (s < 0 || n <= 0) return;
        if (ip != mdns::kGroup && ! Server::lanAddress (ip)) return;   // SPEC 9.1: never a public address
        sockaddr_in to {};
        to.sin_family = AF_INET; to.sin_addr.s_addr = htonl (ip); to.sin_port = htons (p);
        ::sendto (s, d, (size_t) n, 0, (const sockaddr*) &to, sizeof to);
    }
    void openMdns()
    {
        mfd = ::socket (AF_INET, SOCK_DGRAM, 0);
        if (mfd < 0) return;
        const int one = 1;
        ::setsockopt (mfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
       #ifdef SO_REUSEPORT
        ::setsockopt (mfd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one);   // macOS (mDNSResponder holds 5353); Linux >= 3.9 only: may fail, harmless
       #endif
        sockaddr_in a {};
        a.sin_family = AF_INET; a.sin_port = htons (mdns::kPort); a.sin_addr.s_addr = htonl (INADDR_ANY);
        if (::bind (mfd, (sockaddr*) &a, sizeof a) != 0) { if (log) log ("osc: mDNS port 5353 not available (discovery off; the address is on the unit)"); ::close (mfd); mfd = -1; return; }
        const unsigned char ttl = 255;
        ::setsockopt (mfd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof ttl);
        refreshInterfaces (monoSec());
    }
    // re-read the LAN addresses; join the group on new ones; announce when they changed
    void refreshInterfaces (double now)
    {
        refreshAt = now + 30.0;
        uint32_t ip[4]; const int n = lanAddresses (ip, 4);
        bool changed = n != svc.nip;
        for (int i = 0; i < n && ! changed; ++i) changed = ip[i] != svc.ip[i];
        for (int i = 0; i < n; ++i)
        {
            bool have = false; for (int j = 0; j < njoined; ++j) have |= joined[j] == ip[i];
            if (have || njoined >= 4) continue;
            ip_mreq m {};
            m.imr_multiaddr.s_addr = htonl (mdns::kGroup); m.imr_interface.s_addr = htonl (ip[i]);
            if (::setsockopt (mfd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof m) == 0 || errno == EADDRINUSE) joined[njoined++] = ip[i];
        }
        if (! changed) return;
        svc.nip = n; for (int i = 0; i < n; ++i) svc.ip[i] = ip[i];
        if (n > 0) { announceAt[0] = now; announceAt[1] = now + 1.0; }
    }
    // multicast once per LAN interface: the unit has no default route, so a group send needs IP_MULTICAST_IF (as
    // Vban.h's multicast); each interface's copy goes out by that interface
    void multicast (const uint8_t* b, int n)
    {
        for (int i = 0; i < svc.nip; ++i)
        {
            in_addr ia {}; ia.s_addr = htonl (svc.ip[i]);
            if (::setsockopt (mfd, IPPROTO_IP, IP_MULTICAST_IF, &ia, sizeof ia) != 0) continue;
            sendTo (mfd, mdns::kGroup, mdns::kPort, b, n);
        }
    }
    void announce (uint32_t ttl)
    {
        if (mfd < 0 || svc.nip == 0) return;
        uint8_t b[1400];
        const int n = mdns::buildResponse (b, sizeof b, svc, mdns::kPtr | mdns::kSrv | mdns::kTxt | mdns::kA, ttl);
        multicast (b, n);
    }
    void mdnsPacket (double now)
    {
        uint8_t b[1500];
        sockaddr_in from {}; socklen_t fl = sizeof from;
        const ssize_t n = ::recvfrom (mfd, b, sizeof b, 0, (sockaddr*) &from, &fl);
        if (n <= 0) return;
        const uint32_t ip = ntohl (from.sin_addr.s_addr);
        if (! Server::lanAddress (ip)) return;
        bool qu = false;
        const unsigned want = mdns::parseQuery (b, (int) n, svc, qu);
        if (want == 0 || svc.nip == 0) return;
        uint8_t r[1400];
        const uint16_t sport = ntohs (from.sin_port);
        const bool legacy = sport != mdns::kPort;                 // a one-shot resolver: answer it directly, with its id
        const int len = mdns::buildResponse (r, sizeof r, svc, want, 120, legacy ? (uint16_t) (b[0] << 8 | b[1]) : 0);
        if (qu || legacy) { sendTo (mfd, ip, sport, r, len); return; }
        if (want == lastWant && now - lastMulti < 1.0) return;    // RFC 6762 6: the same answer at most once a second
        lastWant = want; lastMulti = now;
        multicast (r, len);
    }
    void loop()
    {
        thread_role ("osc");
        uint8_t buf[kMaxIn];
        pollfd p[3] = { { fd, POLLIN, 0 }, { wake[0], POLLIN, 0 }, { mfd, POLLIN, 0 } };
        const int np = mfd >= 0 ? 3 : 2;
        double next = -1.0;
        while (run.load())
        {
            double now = monoSec();
            for (double& a : announceAt) if (a >= 0.0 && now >= a) { a = -1.0; announce (120); }
            if (mfd >= 0 && now >= refreshAt) refreshInterfaces (now);
            next = srv.tick (now);
            // the sleep: the next feedback tick / lease, an announcement, the 30 s refresh; no client = packets only
            double wait = next;
            for (double a : announceAt) if (a >= 0.0) wait = wait < 0.0 ? a - now : std::min (wait, a - now);
            if (mfd >= 0) wait = wait < 0.0 ? refreshAt - now : std::min (wait, refreshAt - now);
            const int ms = wait < 0.0 ? -1 : (int) std::max (0.0, std::ceil (wait * 1000.0));
            if (::poll (p, (nfds_t) np, ms) < 0) { if (errno == EINTR) continue; break; }
            if (p[1].revents) break;
            now = monoSec();
            if (p[0].revents & POLLIN)
                for (int k = 0; k < 32; ++k)                       // drain what is there (a fader sweep), then tick
                {
                    sockaddr_in from {}; socklen_t fl = sizeof from;
                    const ssize_t n = ::recvfrom (fd, buf, sizeof buf, MSG_DONTWAIT, (sockaddr*) &from, &fl);
                    if (n <= 0) break;
                    srv.receive (buf, (int) n, ntohl (from.sin_addr.s_addr), ntohs (from.sin_port), now);
                }
            if (np == 3 && (p[2].revents & POLLIN)) mdnsPacket (now);
        }
    }
};
} // namespace osc
