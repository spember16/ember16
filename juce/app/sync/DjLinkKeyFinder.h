// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [djkey] PRO DJ LINK key follow: a thread of its own (a slow database query never touches the 50001 beat thread).
// Runs only while SYNC SOURCE = PRO DJ LINK and KEY SOURCE = PRO DJ LINK (Main::applySync). It
//   1. listens 2 s on UDP 50000 to learn the devices and numbers in use, picks a free number from 7 up, then sends a
//      keep-alive every 1.5 s so the players send us their status (UDP 50002);
//   2. follows the master player (status flag 0x20; MASTER PLAYER SELECT 1-4 overrides, as the tempo does);
//   3. takes the key from the status packet (CDJ-3000) or, for a rekordbox track on an older player, from its
//      database server (DjLinkKey.h);
//   4. publishes it (root / minor / seq atomics); the Shell applies it to the project on the UI thread.
// Everything is logged ("djkey:"), raw key bytes and query replies included, for the first sessions on real players.
#pragma once
#include <JuceHeader.h>
#include <atomic>
#include <mutex>
#include "../DjLinkKey.h"
#include "../Log.h"
#if JUCE_LINUX
 #include <ifaddrs.h>
 #include <net/if.h>
 #include <sys/ioctl.h>
 #include <netinet/in.h>
 #include <arpa/inet.h>
 #include <unistd.h>
#else
 #include <ifaddrs.h>
 #include <net/if.h>
 #include <netinet/in.h>
 #include <arpa/inet.h>
#endif

class DjLinkKeyFinder final : public juce::Thread
{
public:
    DjLinkKeyFinder() : juce::Thread ("DjLinkKey") {}
    ~DjLinkKeyFinder() override { stopThread (5000); }    // a query step waits at most 1.5 s and checks for exit

    // published (thread writes, UI reads)
    std::atomic<int> keyRoot { -1 }, seq { 0 }, fromPlayer { 0 };
    std::atomic<bool> keyMinor { true };
    std::atomic<int> masterPick { 0 };                     // UI writes: MASTER PLAYER SELECT (0 AUTO)
    std::atomic<int> ourNumber { 0 };
    juce::String lastInfo() const { std::lock_guard<std::mutex> l (infoLock); return info; }

    // Mac tests: talk to a fake player on loopback
    juce::String testOwnIp, testBroadcast;
    int listenMs = 2000;

    void run() override
    {
        juce::DatagramSocket ann (true), st (false);
        if (! ann.bindToPort (50000)) { say ("djkey: UDP 50000 not available (another DJ Link program running?)"); return; }
        if (! st.bindToPort (50002)) { say ("djkey: UDP 50002 not available"); return; }
        uint8_t ip[4] {}, mac[6] {};
        juce::String bcast = "255.255.255.255";
        localAddress (ip, mac, bcast);
        say ("djkey: on " + juce::String (ip[0]) + "." + juce::String (ip[1]) + "." + juce::String (ip[2]) + "." + juce::String (ip[3])
             + ", broadcast " + bcast + "; listening before announcing");
        const double t0 = now();
        double nextKeep = 0, lastQuery = -100;
        uint8_t buf[1500];
        int number = 0;
        double nextAddr = 0;
        while (! threadShouldExit())
        {
            const double t = now();
            // [bootnet] no address yet (6.12 brings the network up in the background, after the app has started):
            // look again every 2 s, and announce only once there is one (a keep-alive from 0.0.0.0 is no use)
            const bool noIp = (ip[0] | ip[1] | ip[2] | ip[3]) == 0;
            if (noIp && t >= nextAddr)
            {
                nextAddr = t + 2.0;
                localAddress (ip, mac, bcast);
                if ((ip[0] | ip[1] | ip[2] | ip[3]) != 0)
                    say ("djkey: address now " + juce::String (ip[0]) + "." + juce::String (ip[1]) + "." + juce::String (ip[2]) + "." + juce::String (ip[3])
                         + ", broadcast " + bcast);
            }
            if (number == 0 && t - t0 >= listenMs / 1000.0 && (ip[0] | ip[1] | ip[2] | ip[3]) != 0)
            {
                for (int d = 7; d <= 15 && number == 0; ++d) if (! seenRecently (d, t)) number = d;
                if (number == 0) { say ("djkey: no free device number 7-15: not announcing"); wait (2000); continue; }
                ourNumber = number;
                say ("djkey: announcing as device " + juce::String (number) + " (\"EMBER16\")");
            }
            if (number != 0 && t >= nextKeep)
            {
                uint8_t p[djkey::kKeepAliveLen];
                djkey::buildKeepAlive (p, number, "EMBER16", mac, ip, peerCount (t) + 1);
                ann.write (bcast, 50000, p, (int) sizeof p);
                nextKeep = t + 1.5;
            }
            bool got = false;
            if (ann.waitUntilReady (true, 0) == 1)
            {
                juce::String from; int port = 0;
                const int n = ann.read (buf, (int) sizeof buf, false, from, port);
                djkey::Announce a;
                if (n > 0 && djkey::parseKeepAlive (buf, (size_t) n, a) && ! (a.device == number && std::strcmp (a.name, "EMBER16") == 0))
                    noteDevice (a, t);
                got = true;
            }
            if (st.waitUntilReady (true, got ? 0 : 50) == 1)
            {
                juce::String from; int port = 0;
                const int n = st.read (buf, (int) sizeof buf, false, from, port);
                djkey::Status s;
                if (n > 0 && djkey::parseStatus (buf, (size_t) n, s)) onStatus (s, from, t, lastQuery);
            }
        }
        ourNumber = 0;
        say ("djkey: stopped");
    }

private:
    struct Dev { double seen = -100; juce::String ip; juce::String name; bool firstStatusLogged = false; int src = 0; };
    Dev dev[64];
    mutable std::mutex infoLock;
    juce::String info;
    // the followed track: its identity, and what we did about it
    int curPlayer = 0, curSrc = 0, curSlot = 0, curType = 0;
    uint32_t curId = 0;
    uint8_t curRaw[3] { 0xee, 0xee, 0xee };
    int tries = 0;
    double nextTry = 0;
    uint32_t txid = 1;

    static double now() { return juce::Time::getMillisecondCounterHiRes() / 1000.0; }
    void say (const juce::String& s) { logLine (s); std::lock_guard<std::mutex> l (infoLock); info = s; }
    bool seenRecently (int d, double t) const { return d > 0 && d < 64 && t - dev[d].seen < 6.0; }
    int peerCount (double t) const { int n = 0; for (int d = 1; d < 64; ++d) n += seenRecently (d, t); return n; }

    void noteDevice (const djkey::Announce& a, double t)
    {
        if (a.device <= 0 || a.device >= 64) return;
        auto& d = dev[a.device];
        const juce::String ipS = juce::String (a.ip[0]) + "." + juce::String (a.ip[1]) + "." + juce::String (a.ip[2]) + "." + juce::String (a.ip[3]);
        if (t - d.seen > 6.0 || d.ip != ipS) say ("djkey: device " + juce::String (a.device) + " \"" + juce::String (a.name) + "\" at " + ipS);
        d.seen = t; d.ip = ipS; d.name = a.name;
    }

    void localAddress (uint8_t ip[4], uint8_t mac[6], juce::String& bcast)
    {
        if (testOwnIp.isNotEmpty())
        {
            auto parts = juce::StringArray::fromTokens (testOwnIp, ".", "");
            for (int i = 0; i < 4 && i < parts.size(); ++i) ip[i] = (uint8_t) parts[i].getIntValue();
            bcast = testBroadcast.isNotEmpty() ? testBroadcast : testOwnIp;
            return;
        }
        ifaddrs* list = nullptr;
        if (getifaddrs (&list) != 0) return;
        for (auto* a = list; a != nullptr; a = a->ifa_next)
        {
            if (a->ifa_addr == nullptr || a->ifa_addr->sa_family != AF_INET || (a->ifa_flags & IFF_LOOPBACK) || ! (a->ifa_flags & IFF_UP)) continue;
            const auto* in = (const sockaddr_in*) a->ifa_addr;
            std::memcpy (ip, &in->sin_addr, 4);
            if ((a->ifa_flags & IFF_BROADCAST) && a->ifa_broadaddr != nullptr)
            {
                char b[INET_ADDRSTRLEN] {};
                inet_ntop (AF_INET, &((const sockaddr_in*) a->ifa_broadaddr)->sin_addr, b, sizeof b);
                bcast = b;
            }
           #if JUCE_LINUX
            const int fd = ::socket (AF_INET, SOCK_DGRAM, 0);
            if (fd >= 0)
            {
                ifreq r {}; std::strncpy (r.ifr_name, a->ifa_name, IFNAMSIZ - 1);
                if (::ioctl (fd, SIOCGIFHWADDR, &r) == 0) std::memcpy (mac, r.ifr_hwaddr.sa_data, 6);
                ::close (fd);
            }
           #endif
            break;
        }
        freeifaddrs (list);
    }

    void onStatus (const djkey::Status& s, const juce::String& from, double t, double& lastQuery)
    {
        if (s.device <= 0 || s.device >= 64) return;
        auto& d = dev[s.device];
        if (d.ip.isEmpty()) d.ip = from;
        d.src = s.srcPlayer;                                                            // where its track comes from (Link)
        d.seen = juce::jmax (d.seen, t);
        if (! d.firstStatusLogged)
        {
            d.firstStatusLogged = true;
            say ("djkey: status from player " + juce::String (s.device) + " (" + juce::String (s.len) + " bytes"
                 + (s.len > 0x15e ? ", carries a key" : ", no key field: database query") + ")");
        }
        const int pick = masterPick.load();
        if (pick >= 1 && pick <= 6 ? s.device != pick : ! s.master) return;
        const bool sameTrack = s.device == curPlayer && s.srcPlayer == curSrc && s.slot == curSlot && s.trackType == curType && s.rbid == curId;
        if (! sameTrack)
        {
            curPlayer = s.device; curSrc = s.srcPlayer; curSlot = s.slot; curType = s.trackType; curId = s.rbid;
            tries = 0; nextTry = 0; curRaw[0] = curRaw[1] = curRaw[2] = 0xee;
            say ("djkey: master player " + juce::String (s.device) + " track " + juce::String ((juce::int64) s.rbid) + " from player "
                 + juce::String (s.srcPlayer) + " slot " + juce::String (s.slot) + " type " + juce::String (s.trackType)
                 + ", pitch " + juce::String (((double) s.pitch / 0x100000 - 1.0) * 100.0, 2) + " %"
                 + (s.masterTempo >= 0 ? juce::String (", MASTER TEMPO ") + (s.masterTempo ? "on" : "off") : juce::String()));
        }
        if (s.len > 0x15e)                                                              // CDJ-3000: the key is in the packet
        {
            if (std::memcmp (s.keyRaw, curRaw, 3) == 0) return;
            std::memcpy (curRaw, s.keyRaw, 3);
            char hex[16]; std::snprintf (hex, sizeof hex, "%02x %02x %02x", s.keyRaw[0], s.keyRaw[1], s.keyRaw[2]);
            if (s.keyKnown) publish (s.key, s.device, juce::String ("status bytes ") + juce::String (hex));
            else say (juce::String ("djkey: player ") + juce::String (s.device) + " key bytes " + juce::String (hex)
                      + (s.keyOutside ? " (pitch outside a key: kept)" : " (no key: kept)"));
            return;
        }
        if (s.trackType != 1 || s.rbid == 0 || s.slot == 0 || tries >= 3 || t < nextTry) return;   // rekordbox tracks only
        if (t - lastQuery < 1.0) return;
        lastQuery = t; ++tries; nextTry = t + 5.0;
        query (s);
    }

    void publish (djkey::Key k, int player, const juce::String& how)
    {
        if (! k.on()) return;
        keyRoot = k.root; keyMinor = k.minor; fromPlayer = player; ++seq;
        static const char* nm[12] = { "C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
        say ("djkey: key " + juce::String (nm[k.root]) + (k.minor ? "m" : "") + " from player " + juce::String (player) + " (" + how + ")");
    }

    // ---- database query (older players) ----
    bool sendAll (juce::StreamingSocket& s, const std::vector<uint8_t>& b) { return s.write (b.data(), (int) b.size()) == (int) b.size(); }
    bool readMsg (juce::StreamingSocket& s, std::vector<uint8_t>& acc, djkey::Msg& m, int timeoutMs)
    {
        const double end = now() + timeoutMs / 1000.0;
        for (;;)
        {
            const long k = acc.empty() ? 0 : djkey::parseMsg (acc.data(), acc.size(), m);
            if (k < 0) return false;
            if (k > 0) { acc.erase (acc.begin(), acc.begin() + k); return true; }
            const int left = (int) ((end - now()) * 1000.0);
            if (left <= 0 || threadShouldExit() || s.waitUntilReady (true, left) != 1) return false;
            uint8_t b[2048];
            const int n = s.read (b, (int) sizeof b, false);
            if (n <= 0) return false;
            acc.insert (acc.end(), b, b + n);
        }
    }
    void query (const djkey::Status& s)
    {
        const double t = now();
        bool present[5] {}, linked[5] {};
        for (int d = 1; d <= 4; ++d) { present[d] = seenRecently (d, t); linked[d] = d != s.srcPlayer && dev[d].src == s.srcPlayer; }
        const int ask = djkey::askingNumber (ourNumber.load(), s.srcPlayer, present, linked);
        const juce::String ip = s.srcPlayer > 0 && s.srcPlayer < 64 ? dev[s.srcPlayer].ip : juce::String();
        if (ask == 0) { say ("djkey: no key in this player's status, and the database query needs another player (1-4) on the network that has not loaded a track from player " + juce::String (s.srcPlayer) + ": key not followed"); return; }
        if (ip.isEmpty()) { say ("djkey: no address for player " + juce::String (s.srcPlayer)); return; }
        juce::StreamingSocket c;
        if (! c.connect (ip, 12523, 1000)) { say ("djkey: " + ip + ":12523 no answer"); return; }
        static const uint8_t disc[19] = { 0, 0, 0, 0x0f, 'R', 'e', 'm', 'o', 't', 'e', 'D', 'B', 'S', 'e', 'r', 'v', 'e', 'r', 0 };
        uint8_t pb[2] {};
        if (c.write (disc, 19) != 19 || c.waitUntilReady (true, 1000) != 1 || c.read (pb, 2, true) != 2) { say ("djkey: no database port from " + ip); return; }
        c.close();
        if (threadShouldExit()) return;
        const int port = pb[0] << 8 | pb[1];
        juce::StreamingSocket db;
        if (port <= 0 || ! db.connect (ip, port, 1000)) { say ("djkey: database " + ip + ":" + juce::String (port) + " no answer"); return; }
        std::vector<uint8_t> acc;
        const std::vector<uint8_t> hello { 0x11, 0, 0, 0, 1 };
        uint8_t back[5] {};
        if (! sendAll (db, hello) || db.waitUntilReady (true, 1000) != 1 || db.read (back, 5, true) != 5) { say ("djkey: database greeting failed"); return; }
        djkey::Msg m;
        if (threadShouldExit()) return;
        if (! sendAll (db, djkey::encode (0xfffffffe, 0x0000, { (uint32_t) ask })) || ! readMsg (db, acc, m, 1500) || m.type != 0x4000)
        { say ("djkey: database setup refused (asking as player " + juce::String (ask) + ")"); return; }
        const uint32_t ctx = djkey::dmst (ask, s.slot, s.trackType);
        if (! sendAll (db, djkey::encode (txid++, 0x2002, { ctx, s.rbid })) || ! readMsg (db, acc, m, 1500) || m.type != 0x4000 || m.args.size() < 2)
        { say ("djkey: metadata request refused (type " + juce::String::toHexString (m.type) + ")"); return; }
        const uint32_t count = m.args[1].num;
        if (count == 0 || count == 0xffffffffu || count > 64) { say ("djkey: no metadata for track " + juce::String ((juce::int64) s.rbid) + " (" + juce::String ((juce::int64) count) + ")"); return; }
        if (! sendAll (db, djkey::encode (txid++, 0x3000, { ctx, 0, count, 0, count, 0 }))) return;
        std::string keyText, title;
        int items = 0;
        for (int guard = 0; guard < 80; ++guard)
        {
            if (! readMsg (db, acc, m, 1500)) { say ("djkey: menu read ended early"); break; }
            if (m.type == 0x4201) break;
            int type; std::string label;
            if (djkey::menuItem (m, type, label))
            {
                ++items;
                if (type == 0x0f) keyText = label;
                if (type == 0x04) title = label;
            }
        }
        sendAll (db, djkey::teardown());
        db.close();
        say ("djkey: \"" + juce::String (juce::CharPointer_UTF8 (title.c_str())) + "\": " + juce::String (items) + " items, key text \""
             + juce::String (juce::CharPointer_UTF8 (keyText.c_str())) + "\" (asked as player " + juce::String (ask) + ")");
        const auto k = djkey::keyFromText (keyText);
        if (k.on()) publish (k, s.device, "database");
        else if (! keyText.empty()) say ("djkey: key text not understood: kept");
        tries = 3;                                                                       // answered: no retry
    }
};
