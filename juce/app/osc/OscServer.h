// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [osc] The SP16-OSC 0.1 core server: clients, subscriptions, leases, coalescing, echo guard, rate limits and the
// address dispatch. Plain C++, no sockets, no JUCE: OscNet.h feeds it packets and gives it a send function; the Mac
// tests (tools/osc_test.cpp) and the host harness drive it directly with their own clock.
//
// Threads: receive() and tick() run on the osc thread only. The UI thread talks to it through three lock-free
// things: takeCmd() (the control commands, SPSC ring), snapshot (the state, triple buffer) and the atomics
// (clientCount, loadHigh, mode).
//
// Choices where the spec leaves room (listed as spec gaps in the phase 1 report):
//   - a client is where its feedback goes: its IP and the reply port of its /sp16/hello or /sp16/subscribe, or (an
//     implicit client) its IP and the feedback port (9017). Messages from another source port of the same IP join
//     that client (a controller restarted on a new port, one-shot command-line sends), so they never pile up as
//     ghost clients that double-send or evict a real controller.
//   - a client that sends /sp16/subscribe becomes explicit: only its subscriptions apply (10 s lease, renewed by any
//     message); when they lapse the client is forgotten (its next message starts it again, implicit, full state).
//   - /sp16/get and /sp16/subscribe take a profile name ("core") or an OSC 1.0 address pattern ('*' stays inside one
//     path part, so "/sp16/*" matches only one-part addresses such as /sp16/bpm).
#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <functional>
#include "OscCodec.h"
#include "OscState.h"

namespace osc
{
constexpr int kInPort = 9016, kFeedbackPort = 9017;            // SPEC 3.1
constexpr int kMaxClients = 8;                                  // SPEC 6.5
constexpr int kMaxSubs = 8;                                     // per client
constexpr double kImplicitLease = 300.0, kExplicitLease = 10.0, kEchoHold = 0.25;
constexpr double kEventsPerSec = 200.0, kMsgsPerSec = 2000.0, kBytesPerSec = 1.0e6;

// a control command for the UI thread (Shell::oscTick applies it on the panel's own paths)
struct Cmd
{
    enum Kind : uint8_t
    {
        Play, Stop, Toggle, Rec, Bpm, BpmDelta, Tap, SelectTrack, Mute, Solo, Volume, Pan, Send, Master,
        Pad, PadHit, Scene, Pattern, KnobDelta, EncDelta, EncPush, XyX, XyY, XyTouch
    } kind = Play;
    int8_t n = 0;                                               // 0-based track / pad / knob / scene / pattern
    float v = 0.0f;
};

class Server
{
public:
    // config (set before start; the strings are shown in /sp16/hello and mDNS)
    char appName[16] { "EMBER16" }, appVersion[32] { "dev" }, unitName[48] { "SP-16" }, deviceId[12] { "0000" };
    int feedbackPort = kFeedbackPort;
    double tickHz = 30.0;                                       // SPEC 6.5 default feedback tick

    std::atomic<int> mode { 2 };                                // 1 FEEDBACK ONLY (input ignored), 2 ON
    std::atomic<bool> loadHigh { false };                       // audio load >= 80 % or a dropout: half the tick
    std::atomic<int> clientCount { 0 };                         // the UI fills the snapshot only while > 0
    Snapshot snapshot;
    // where packets go: ip / port in host order (the net layer refuses non-LAN targets again)
    std::function<void (uint32_t ip, uint16_t port, const uint8_t* p, int n)> send;
    // the app's time as an OSC (NTP) time tag, for /sp16/pong
    std::function<uint64_t()> ntpNow;

    // counters (tests, log)
    int packetsIn = 0, malformed = 0, refused = 0, cmdDropped = 0;

    // ---- the UI thread ----------------------------------------------------------------------------------------------
    bool takeCmd (Cmd& c)
    {
        const unsigned t = tail.load (std::memory_order_relaxed);
        if (head.load (std::memory_order_acquire) == t) return false;
        c = ring[t % kRing];
        tail.store (t + 1, std::memory_order_release);
        return true;
    }

    // ---- the osc thread ---------------------------------------------------------------------------------------------
    // SPEC 9.1: only private, link-local and loopback senders (host order)
    static bool lanAddress (uint32_t ip)
    {
        const uint32_t a = ip >> 24, b = (ip >> 16) & 255;
        return a == 10 || a == 127 || (a == 172 && b >= 16 && b <= 31) || (a == 192 && b == 168) || (a == 169 && b == 254);
    }

    void receive (const uint8_t* p, int n, uint32_t ip, uint16_t port, double now)
    {
        ++packetsIn;
        if (! lanAddress (ip)) { ++refused; return; }
        if (n < 8 || (std::memcmp (p, "/sp16/", 6) != 0 && std::memcmp (p, "#bundle", 8) != 0)) return;   // not ours: no client
        Client* c = nullptr;
        const Parse r = parse (p, n, [&] (const Msg& m)
        {
            if (std::strncmp (m.address, "/sp16/", 6) != 0) return;
            if (c == nullptr) c = client (ip, port, replyPortOf (m), now);
            if (c != nullptr) handle (*c, m, now);
        });
        if (r != Parse::Ok) ++malformed;
    }

    // feedback for every client whose tick is due; leases. Returns seconds until the next call is needed (-1 = no
    // client: the net thread may sleep until a packet comes).
    double tick (double now)
    {
        const State* st = nullptr;
        if (snapshot.read (st)) haveState = true;
        refill (now);
        double next = -1.0;
        for (auto& c : clients)
        {
            if (! c.used) continue;
            if (now - c.lastHeard > (c.explicitMode ? kExplicitLease : kImplicitLease)) { drop (c); continue; }
            if (now >= c.nextTick)                               // (also without a state yet: never a 0 ms poll)
            {
                const double period = 1.0 / std::max (1.0, c.rate) * (loadHigh.load (std::memory_order_relaxed) ? 2.0 : 1.0);
                c.nextTick = std::max (c.nextTick + period, now + period * 0.5);
                if (haveState)
                {
                    if (c.pendingGet[0] != 0) { sendGet (c, *st, c.pendingGet); c.pendingGet[0] = 0; }
                    feedback (c, *st, now);
                }
            }
            if (c.dropped > 0 && now - c.droppedAt >= 1.0) reportDropped (c, now);
            const double lease = c.lastHeard + (c.explicitMode ? kExplicitLease : kImplicitLease) - now;
            const double due = std::min (std::max (0.0, c.nextTick - now), std::max (0.0, lease));
            next = next < 0.0 ? due : std::min (next, due);
        }
        return next;
    }

    // all clients go (OSC switched off): their held pads are released through the command ring
    void dropAll() { for (auto& c : clients) if (c.used) drop (c); }

private:
    enum Opt : unsigned { kErrors = 1, kNoEcho = 2, kTextSuffix = 4, kFlat = 8 };
    struct Sub { char pattern[64] {}; bool core = false; double rate = 30.0; };
    struct Client
    {
        bool used = false, explicitMode = false;
        uint32_t ip = 0; uint16_t srcPort = 0, replyPort = 0;
        double lastHeard = 0.0, nextTick = 0.0, rate = 30.0;
        Sub subs[kMaxSubs]; int nsubs = 0;
        unsigned opts = 0;
        char suffix[16] {};
        uint64_t sent[kSlotMax] {};                              // hash of the value last sent per slot, 0 = never
        double touched[kSlotMax] {};                                  // this client's own input on a slot (echo guard)
        uint8_t want[kSlotMax] {};
        uint32_t heldPads = 0; bool heldXy = false;
        char pendingGet[64] {};                                  // a /sp16/get that came before the first state
        double evTokens = kEventsPerSec; double evAt = 0.0;
        int dropped = 0; double droppedAt = 0.0;
        double heard = 0.0;                                      // LRU order
    };
    Client clients[kMaxClients];
    bool haveState = false;
    double gMsgs = kMsgsPerSec, gBytes = kBytesPerSec, gAt = -1.0;
    static constexpr int kRing = 256;
    Cmd ring[kRing];
    std::atomic<unsigned> head { 0 }, tail { 0 };

    void refill (double now)
    {
        if (gAt < 0.0) gAt = now;
        const double dt = std::max (0.0, now - gAt); gAt = now;
        gMsgs = std::min (kMsgsPerSec, gMsgs + dt * kMsgsPerSec);
        gBytes = std::min (kBytesPerSec, gBytes + dt * kBytesPerSec);
    }
    bool budget (int bytes, int msgs)
    {
        if (gMsgs < msgs || gBytes < bytes) return false;
        gMsgs -= msgs; gBytes -= bytes; return true;
    }

    void push (const Cmd& c)
    {
        const unsigned h = head.load (std::memory_order_relaxed);
        if (h - tail.load (std::memory_order_acquire) >= (unsigned) kRing) { ++cmdDropped; return; }
        ring[h % kRing] = c;
        head.store (h + 1, std::memory_order_release);
    }

    // the reply port a message names (hello / subscribe), 0 = none
    static uint16_t replyPortOf (const Msg& m)
    {
        double d;
        const char* a = m.address + 6;
        if ((! std::strcmp (a, "hello") || ! std::strcmp (a, "subscribe")) && m.num (1, d) && d >= 1 && d <= 65535) return (uint16_t) d;
        return 0;
    }
    Client* client (uint32_t ip, uint16_t port, uint16_t reply, double now)
    {
        Client* found = nullptr;
        for (auto& c : clients) if (c.used && c.ip == ip && c.srcPort == port) { found = &c; break; }
        if (found == nullptr)                                    // the same feedback target from another source port
            for (auto& c : clients)
                if (c.used && c.ip == ip && (reply != 0 ? c.replyPort == reply : (c.replyPort == 0 && ! c.explicitMode))) { found = &c; break; }
        if (found != nullptr) { found->srcPort = port; found->lastHeard = found->heard = now; return found; }
        Client* slot = nullptr;
        for (auto& c : clients) if (! c.used) { slot = &c; break; }
        if (slot == nullptr)                                     // full: the least recently heard goes (SPEC 6.5)
        {
            slot = &clients[0];
            for (auto& c : clients) if (c.heard < slot->heard) slot = &c;
            drop (*slot);
        }
        if (clientCount.load() == 0)                             // the first client: the last state may be old (the UI
        {                                                        // stops publishing without clients): wait for a new one
            const State* old = nullptr;
            snapshot.read (old);
            haveState = false;
        }
        *slot = Client {};
        slot->used = true; slot->ip = ip; slot->srcPort = port;
        slot->lastHeard = slot->heard = now; slot->nextTick = now; slot->rate = tickHz;
        slot->evAt = now;
        wantCore (*slot);
        clientCount.fetch_add (1);
        return slot;
    }
    // a hello / subscribe names reply port R: another client of this IP that was fed at R is the same controller
    void setReply (Client& c, uint16_t r)
    {
        for (auto& d : clients) if (&d != &c && d.used && d.ip == c.ip && (d.replyPort != 0 ? d.replyPort : (uint16_t) feedbackPort) == r) drop (d);
        c.replyPort = r;
    }
    void drop (Client& c)
    {
        if (! c.used) return;
        for (int k = 0; k < kTracks; ++k) if (c.heldPads >> k & 1u) push ({ Cmd::Pad, (int8_t) k, 0.0f });   // SPEC 5.4: no hanging note
        if (c.heldXy) push ({ Cmd::XyTouch, 0, 0.0f });
        c.used = false;
        clientCount.fetch_sub (1);
    }
    void wantCore (Client& c) { const int n = Slots::get().count(); for (int k = 0; k < n; ++k) c.want[k] = 1; }
    void rebuildWant (Client& c)
    {
        const auto& sl = Slots::get();
        c.rate = 1.0;
        for (int k = 0; k < sl.count(); ++k) c.want[k] = 0;
        for (int i = 0; i < c.nsubs; ++i)
        {
            c.rate = std::max (c.rate, c.subs[i].rate);
            for (int k = 0; k < sl.count(); ++k) if (c.subs[i].core || match (c.subs[i].pattern, sl[k].addr)) c.want[k] = 1;
        }
        if (c.nsubs == 0) c.rate = tickHz;
    }
    uint16_t dest (const Client& c) const { return c.replyPort != 0 ? c.replyPort : (uint16_t) feedbackPort; }

    // ---- sending --------------------------------------------------------------------------------------------------
    void out (const Client& c, const uint8_t* p, int n) { if (send) send (c.ip, dest (c), p, n); }
    // a reply / event (not coalesced): the per-client event cap (SPEC 6.5) and the total budget
    bool event (Client& c, const Writer& w, double now)
    {
        if (w.size() == 0) return false;
        c.evTokens = std::min (kEventsPerSec, c.evTokens + (now - c.evAt) * kEventsPerSec); c.evAt = now;
        if (c.evTokens < 1.0 || ! budget (w.size(), 1)) { ++c.dropped; return false; }
        c.evTokens -= 1.0;
        out (c, w.data(), w.size());
        return true;
    }
    void reportDropped (Client& c, double now)
    {
        uint8_t b[64]; Writer w (b, sizeof b);
        w.begin ("/sp16/dropped", "i"); w.i (c.dropped);
        c.dropped = 0; c.droppedAt = now;
        if (budget (w.size(), 1)) out (c, w.data(), w.size());
    }
    void error (Client& c, const char* address, const char* reason, double now)
    {
        if (! (c.opts & kErrors)) return;
        uint8_t b[256]; Writer w (b, sizeof b);
        w.begin ("/sp16/error", "ss"); w.s (address); w.s (reason);
        event (c, w, now);
    }
    static int encode (const Slot& sl, const Value& v, const char* suffix, uint8_t* b, int cap)
    {
        char a[64];
        const char* addr = sl.addr;
        if (suffix != nullptr) { std::snprintf (a, sizeof a, "%s%s", sl.addr, suffix); addr = a; }
        Writer w (b, cap);
        switch (v.type)
        {
            case 'i': w.begin (addr, "i"); w.i (v.i); break;
            case 'f': w.begin (addr, "f"); w.f (v.f); break;
            case 'F': w.begin (addr, "ff"); w.f (v.f); w.f (v.f2); break;
            default: w.begin (addr, "s"); w.s (v.s); break;
        }
        return w.size();
    }
    // send the current value of slots (all = every slot `want` marks, else those matching `pattern` / core)
    template <typename Pick>
    void sendSlots (Client& c, const State& st, Pick&& pick, bool remember)
    {
        const auto& sl = Slots::get();
        Packer pk;
        auto emit = [&] (const uint8_t* p, int n) { out (c, p, n); };
        uint8_t m[160];
        for (int k = 0; k < sl.count(); ++k)
        {
            if (! pick (k)) continue;
            const Value v = Slots::value (st, sl[k]);
            const int n = encode (sl[k], v, nullptr, m, sizeof m);
            if (n == 0 || ! budget (n, 1)) continue;
            pk.add (m, n, emit);
            if ((c.opts & kTextSuffix) && v.type == 's')
                if (const int n2 = encode (sl[k], v, c.suffix, m, sizeof m); n2 > 0 && budget (n2, 1)) pk.add (m, n2, emit);
            if (remember) c.sent[k] = v.hash();
        }
        pk.flush (emit);
    }
    void sendGet (Client& c, const State& st, const char* pat)
    {
        const bool core = isProfile (pat);
        sendSlots (c, st, [&] (int k) { return core || match (pat, Slots::get()[k].addr); }, false);
    }
    void feedback (Client& c, const State& st, double now)
    {
        const auto& sl = Slots::get();
        Packer pk;
        auto emit = [&] (const uint8_t* p, int n) { out (c, p, n); };
        uint8_t m[160];
        for (int k = 0; k < sl.count(); ++k)
        {
            if (! c.want[k]) continue;
            const Value v = Slots::value (st, sl[k]);
            const uint64_t h = v.hash();
            if (h == c.sent[k]) continue;
            if (c.touched[k] > 0.0)                              // SPEC 4.5 echo guard: not while this client moves it,
            {                                                    // the settled value once, 250 ms after its last change
                if (now - c.touched[k] < kEchoHold) continue;
                c.touched[k] = 0.0;
                if (c.opts & kNoEcho) { c.sent[k] = h; continue; }
            }
            const int n = encode (sl[k], v, nullptr, m, sizeof m);
            if (n == 0 || ! budget (n, 1)) continue;             // over the total budget: stays changed, next tick
            pk.add (m, n, emit);
            if ((c.opts & kTextSuffix) && v.type == 's')
                if (const int n2 = encode (sl[k], v, c.suffix, m, sizeof m); n2 > 0 && budget (n2, 1)) pk.add (m, n2, emit);
            c.sent[k] = h;
        }
        pk.flush (emit);
    }

    // ---- input ----------------------------------------------------------------------------------------------------
    static bool parseOptions (const char* o, unsigned& opts, char* suffix, int sn)
    {
        opts = 0; suffix[0] = 0;
        if (o == nullptr) return true;
        char buf[128]; std::snprintf (buf, sizeof buf, "%s", o);
        for (char* t = buf; t != nullptr && *t != 0;)
        {
            char* comma = std::strchr (t, ',');
            if (comma != nullptr) *comma = 0;
            if (! std::strcmp (t, "errors")) opts |= kErrors;
            else if (! std::strcmp (t, "noecho")) opts |= kNoEcho;
            else if (! std::strcmp (t, "flat")) opts |= kFlat;
            else if (! std::strncmp (t, "textsuffix=", 11) && t[11] == '/') { opts |= kTextSuffix; std::snprintf (suffix, (size_t) sn, "%s", t + 11); }
            t = comma != nullptr ? comma + 1 : nullptr;          // other options (visuals / graphics) are ignored in core
        }
        return true;
    }
    static bool isProfile (const char* p) { return p[0] != '/'; }
    static bool coreProfile (const char* p) { return ! std::strcmp (p, "core") || ! std::strcmp (p, "core/1"); }
    // this client changed the slot: no echo while it moves it, then the settled value once (SPEC 4.5), also when the
    // app refused the change and the value did not move (SPEC 5.1: a refused PLAY reads back 0)
    void touch (Client& c, int slot, double now) { if (slot >= 0) { c.touched[slot] = now; c.sent[slot] = 0; } }

    void handle (Client& c, const Msg& m, double now)
    {
        const char* a = m.address + 6;                           // past "/sp16/"
        const State* st = nullptr;
        if (snapshot.read (st)) haveState = true;                // (newest state; also used for `locked`)
        if (system (c, m, a, now, st)) return;
        if (mode.load (std::memory_order_relaxed) != 2) { error (c, m.address, "read-only", now); return; }
        if (! control (c, m, a, now, st)) error (c, m.address, "unknown", now);
    }

    bool system (Client& c, const Msg& m, const char* a, double now, const State* st)
    {
        uint8_t b[512]; Writer w (b, sizeof b);
        double d;
        if (! std::strcmp (a, "hello"))
        {
            if (m.num (1, d) && d >= 1 && d <= 65535) setReply (c, (uint16_t) d);
            w.begin ("/sp16/hello", "sssss"); w.s ("0.1").s (appName).s (appVersion).s (unitName).s (deviceId);
            event (c, w, now);
            return true;
        }
        if (! std::strcmp (a, "profiles")) { w.begin ("/sp16/profiles", "s"); w.s ("core/1"); event (c, w, now); return true; }
        if (! std::strcmp (a, "ping"))
        {
            w.begin ("/sp16/pong", "it"); w.i (m.num (0, d) ? (int32_t) std::lround (d) : 0).t (ntpNow ? ntpNow() : 1);
            event (c, w, now);
            return true;
        }
        if (! std::strcmp (a, "bye")) { drop (c); return true; }
        if (! std::strcmp (a, "subscribe"))
        {
            const char* pat = nullptr; const char* opt = nullptr;
            if (! m.str (0, pat) || pat[0] == 0) { error (c, m.address, "range", now); return true; }
            double rate = 30.0;
            if (m.num (1, d) && d >= 1 && d <= 65535) setReply (c, (uint16_t) d);
            if (m.num (2, d) && d > 0) rate = std::min (60.0, std::max (1.0, d));
            m.str (3, opt);
            const bool profile = isProfile (pat), core = profile && coreProfile (pat);
            int lease = (profile && ! core) || std::strlen (pat) >= sizeof (Sub::pattern) ? 0 : (int) kExplicitLease;
            if (lease > 0)
            {
                if (! c.explicitMode) { c.explicitMode = true; c.nsubs = 0; }
                int i = 0;
                while (i < c.nsubs && std::strcmp (c.subs[i].pattern, pat) != 0) ++i;
                if (i == c.nsubs) { if (c.nsubs < kMaxSubs) ++c.nsubs; else lease = 0; }
                if (lease > 0)
                {
                    auto& s = c.subs[i];
                    std::snprintf (s.pattern, sizeof s.pattern, "%s", pat);
                    s.core = core; s.rate = rate;
                    parseOptions (opt, c.opts, c.suffix, sizeof c.suffix);
                    rebuildWant (c);
                    c.nextTick = now;
                }
            }
            w.begin ("/sp16/subscribed", "sif"); w.s (pat).i (lease).f ((float) rate);
            event (c, w, now);
            if (lease > 0 && haveState && st != nullptr)        // the snapshot: every matching value once, now
                sendSlots (c, *st, [&] (int k) { return core || match (pat, Slots::get()[k].addr); }, true);
            return true;
        }
        if (! std::strcmp (a, "unsubscribe"))
        {
            const char* pat = nullptr;
            if (! m.str (0, pat) || pat[0] == 0) c.nsubs = 0;
            else
                for (int i = 0; i < c.nsubs; ++i)
                    if (! std::strcmp (c.subs[i].pattern, pat)) { c.subs[i] = c.subs[--c.nsubs]; break; }
            if (c.explicitMode) rebuildWant (c);
            if (c.explicitMode && c.nsubs == 0) for (int k = 0; k < Slots::get().count(); ++k) c.want[k] = 0;
            return true;
        }
        if (! std::strcmp (a, "get"))
        {
            const char* pat = nullptr;
            if (! m.str (0, pat)) pat = "core";
            if (isProfile (pat) && ! coreProfile (pat)) { error (c, m.address, "profile-off", now); return true; }
            if (! haveState || st == nullptr) { std::snprintf (c.pendingGet, sizeof c.pendingGet, "%s", pat); c.nextTick = now; return true; }
            sendGet (c, *st, pat);
            return true;
        }
        if (! std::strcmp (a, "pair")) { w.begin ("/sp16/pair", "i"); w.i (1); event (c, w, now); return true; }   // pairing is off: always ok
        if (! std::strcmp (a, "subscribed") || ! std::strcmp (a, "pong") || ! std::strcmp (a, "error") || ! std::strcmp (a, "dropped")) return true;
        return false;
    }

    // "track/3/volume" -> parts; numbers 1-based in the path
    static int split (const char* a, const char* part[6], int len[6])
    {
        int n = 0;
        while (*a != 0 && n < 6)
        {
            const char* e = a; while (*e != 0 && *e != '/') ++e;
            part[n] = a; len[n] = (int) (e - a); ++n;
            a = *e == '/' ? e + 1 : e;
        }
        return *a == 0 ? n : -1;
    }
    static bool is (const char* p, int l, const char* w) { return (int) std::strlen (w) == l && std::memcmp (p, w, (size_t) l) == 0; }
    static int index (const char* p, int l, int max)            // "1".."max" -> 0-based, -1 = not an index
    {
        if (l < 1 || l > 3) return -1;
        int v = 0;
        for (int i = 0; i < l; ++i) { if (p[i] < '0' || p[i] > '9') return -1; v = v * 10 + (p[i] - '0'); }
        return v >= 1 && v <= max ? v - 1 : -1;
    }
    static float clamp01 (double v) { return (float) (v < 0.0 ? 0.0 : v > 1.0 ? 1.0 : v); }

    bool control (Client& c, const Msg& m, const char* a, double now, const State* st)
    {
        const char* p[6]; int l[6];
        const int n = split (a, p, l);
        if (n <= 0) return false;
        const auto& sl = Slots::get();
        double v = 0.0;
        const bool hasV = m.num (0, v);
        const bool locked = st != nullptr && haveState && st->locked;
        auto need = [&] { if (! hasV) error (c, m.address, "range", now); return hasV; };
        if (is (p[0], l[0], "transport") && n == 2)
        {
            if (is (p[1], l[1], "play")) { if (need()) { push ({ Cmd::Play, 0, v > 0 ? 1.0f : 0.0f }); touch (c, sl.of (F::Play), now); } return true; }
            if (is (p[1], l[1], "stop")) { if (m.trigger()) push ({ Cmd::Stop, 0, 1.0f }); return true; }
            if (is (p[1], l[1], "toggle")) { if (m.trigger()) push ({ Cmd::Toggle, 0, 1.0f }); return true; }
            if (is (p[1], l[1], "rec")) { if (need()) { push ({ Cmd::Rec, 0, v > 0 ? 1.0f : 0.0f }); touch (c, sl.of (F::Rec), now); } return true; }
            return false;
        }
        if (is (p[0], l[0], "bpm"))
        {
            if (n == 2 && is (p[1], l[1], "locked")) { error (c, m.address, "read-only", now); return true; }
            if (n > 2) return false;
            if (locked)
            {
                if (n == 1) touch (c, sl.of (F::Bpm), now);      // the controller's fader goes back to the tempo playing
                error (c, m.address, "locked", now);
                return true;
            }
            if (n == 1) { if (need()) { push ({ Cmd::Bpm, 0, (float) std::min (300.0, std::max (20.0, v)) }); touch (c, sl.of (F::Bpm), now); } return true; }
            if (is (p[1], l[1], "delta")) { if (need()) push ({ Cmd::BpmDelta, 0, (float) std::min (280.0, std::max (-280.0, v)) }); return true; }
            if (is (p[1], l[1], "tap")) { if (m.trigger()) push ({ Cmd::Tap, 0, 1.0f }); return true; }
            return false;
        }
        if (is (p[0], l[0], "track"))
        {
            if (n == 2 && is (p[1], l[1], "select"))
            {
                if (! need()) return true;
                const int t = (int) std::lround (v);
                if (t < 1 || t > kTracks) { error (c, m.address, "range", now); return true; }
                push ({ Cmd::SelectTrack, (int8_t) (t - 1), 1.0f }); touch (c, sl.of (F::Selected), now);
                return true;
            }
            if (n != 3) return false;
            const int t = index (p[1], l[1], kTracks);
            if (t < 0) return false;
            if (is (p[2], l[2], "select")) { if (m.trigger()) push ({ Cmd::SelectTrack, (int8_t) t, 1.0f }); return true; }
            static const struct { const char* w; Cmd::Kind k; F f; bool toggle; } mix[] = {
                { "mute", Cmd::Mute, F::TrMute, true }, { "solo", Cmd::Solo, F::TrSolo, true },
                { "volume", Cmd::Volume, F::TrVolume, false }, { "pan", Cmd::Pan, F::TrPan, false }, { "send", Cmd::Send, F::TrSend, false } };
            for (const auto& x : mix)
                if (is (p[2], l[2], x.w))
                {
                    if (! need()) return true;
                    push ({ x.k, (int8_t) t, x.toggle ? (v > 0 ? 1.0f : 0.0f) : clamp01 (v) });
                    touch (c, sl.of (x.f, t), now);
                    return true;
                }
            if (is (p[2], l[2], "name") || is (p[2], l[2], "color") || is (p[2], l[2], "type")) { error (c, m.address, "read-only", now); return true; }
            return false;
        }
        if (n == 2 && is (p[0], l[0], "master") && is (p[1], l[1], "volume"))
        { if (need()) { push ({ Cmd::Master, 0, clamp01 (v) }); touch (c, sl.of (F::Master), now); } return true; }
        if (is (p[0], l[0], "pad"))
        {
            if (n == 2 && is (p[1], l[1], "mode")) { error (c, m.address, "read-only", now); return true; }
            const int k = n >= 2 ? index (p[1], l[1], kTracks) : -1;
            if (k < 0) return false;
            if (n == 2)
            {
                const float vel = hasV ? clamp01 (v) : 1.0f;     // no argument: a press at full velocity (a trigger)
                if (vel > 0.0f) c.heldPads |= 1u << k; else c.heldPads &= ~(1u << k);
                push ({ Cmd::Pad, (int8_t) k, vel });
                return true;
            }
            if (n == 3 && is (p[2], l[2], "hit")) { const float vel = hasV ? clamp01 (v) : 1.0f; if (vel > 0.0f) push ({ Cmd::PadHit, (int8_t) k, vel }); return true; }
            return false;
        }
        if (is (p[0], l[0], "scene") || is (p[0], l[0], "pattern"))
        {
            const bool scene = p[0][0] == 's';
            const Cmd::Kind kind = scene ? Cmd::Scene : Cmd::Pattern;
            const int count = st != nullptr && haveState ? (scene ? st->sceneCount : st->patternCount) : 64;
            if (n == 1)
            {
                if (! need()) return true;
                const int s = (int) std::lround (v);
                if (s < 1 || s > count) { error (c, m.address, "range", now); return true; }
                push ({ kind, (int8_t) (s - 1), 1.0f }); touch (c, sl.of (scene ? F::Scene : F::Pattern), now);
                return true;
            }
            if (n == 2 && (is (p[1], l[1], "count") || is (p[1], l[1], "queued"))) { error (c, m.address, "read-only", now); return true; }
            if (n == 3 && is (p[2], l[2], "select"))
            {
                const int s = index (p[1], l[1], kSel);
                if (s < 0) return false;
                if (! m.trigger()) return true;
                if (s + 1 > count) { error (c, m.address, "range", now); return true; }
                push ({ kind, (int8_t) s, 1.0f });
                return true;
            }
            return false;
        }
        if (is (p[0], l[0], "knob") && n == 3)
        {
            const int k = index (p[1], l[1], kKnobs);
            if (k < 0) return false;
            if (is (p[2], l[2], "delta")) { if (need() && std::lround (v) != 0) push ({ Cmd::KnobDelta, (int8_t) k, (float) std::min (64.0, std::max (-64.0, v)) }); return true; }
            if (is (p[2], l[2], "label") || is (p[2], l[2], "text")) { error (c, m.address, "read-only", now); return true; }
            if (is (p[2], l[2], "value")) { error (c, m.address, "read-only", now); return true; }   // no absolute knobs in 0.1 phase 1
            return false;
        }
        if (is (p[0], l[0], "encoder") && n == 2)
        {
            if (is (p[1], l[1], "delta")) { if (need() && std::lround (v) != 0) push ({ Cmd::EncDelta, 0, (float) std::min (64.0, std::max (-64.0, v)) }); return true; }
            if (is (p[1], l[1], "push")) { if (m.trigger()) push ({ Cmd::EncPush, 0, 1.0f }); return true; }
            return false;
        }
        if (is (p[0], l[0], "xy"))
        {
            if (n == 1)
            {
                double y;
                if (! hasV || ! m.num (1, y)) { error (c, m.address, "range", now); return true; }
                push ({ Cmd::XyX, 0, clamp01 (v) }); push ({ Cmd::XyY, 0, clamp01 (y) });
                touch (c, sl.of (F::Xy), now); touch (c, sl.of (F::XyX), now); touch (c, sl.of (F::XyY), now);
                return true;
            }
            if (n != 2) return false;
            if (is (p[1], l[1], "x") || is (p[1], l[1], "y"))
            {
                if (! need()) return true;
                const bool x = p[1][0] == 'x';
                push ({ x ? Cmd::XyX : Cmd::XyY, 0, clamp01 (v) });
                touch (c, sl.of (x ? F::XyX : F::XyY), now); touch (c, sl.of (F::Xy), now);
                return true;
            }
            if (is (p[1], l[1], "touch"))
            {
                if (! need()) return true;
                c.heldXy = v > 0;
                push ({ Cmd::XyTouch, 0, v > 0 ? 1.0f : 0.0f }); touch (c, sl.of (F::XyTouch), now);
                return true;
            }
            return false;
        }
        return false;
    }
};
} // namespace osc
