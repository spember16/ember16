// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [osc] SPEC 3.4 discovery: a minimal mDNS / DNS-SD responder for one service, _osc._udp (RFC 6762 / 6763). Packets
// only (plain C++, Mac tests); OscNet.h owns the socket. What it answers:
//   PTR _services._dns-sd._udp.local -> _osc._udp.local          (service enumeration)
//   PTR _osc._udp.local              -> <unit> (EMBER16)._osc._udp.local
//   SRV / TXT of that instance       -> sp16-<id>.local:9016, the SPEC 3.4 TXT keys in order
//   A sp16-<id>.local                -> the unit's LAN IPv4 addresses
// Not done (0.1 phase 1): probing / conflict renaming, known-answer suppression, IPv6 (AAAA), legacy unicast question
// echo. Query parsing is bounds-checked; compression pointers must point backwards and at most 16 are followed.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cctype>

namespace osc::mdns
{
constexpr uint16_t kPort = 5353;
constexpr uint32_t kGroup = 0xe00000fbu;                         // 224.0.0.251
enum : unsigned { kEnum = 1, kPtr = 2, kSrv = 4, kTxt = 8, kA = 16, kAll = 31 };
enum : uint16_t { tA = 1, tPtr = 12, tTxt = 16, tSrv = 33, tAny = 255 };

struct Service
{
    char instance[64] {};                                         // "SP-16 (EMBER16)"
    char host[32] {};                                             // "sp16-a3f9" (".local" added)
    uint16_t port = 9016;
    char txt[8][48] {};                                           // "key=value", in order
    int ntxt = 0;
    uint32_t ip[4] {};                                            // host order
    int nip = 0;
};

namespace detail
{
// a name at `off` (compression followed) into "a.b.c" (lower case, no final dot); returns the offset after the name
// in the packet, -1 = malformed
inline int readName (const uint8_t* p, int n, int off, char* out, int cap)
{
    int o = 0, end = -1, jumps = 0, at = off;
    out[0] = 0;
    while (true)
    {
        if (at >= n) return -1;
        const uint8_t len = p[at];
        if (len == 0) { if (end < 0) end = at + 1; break; }
        if ((len & 0xc0) == 0xc0)
        {
            if (at + 1 >= n || ++jumps > 16) return -1;
            const int to = (len & 0x3f) << 8 | p[at + 1];
            if (to >= at) return -1;                              // only backwards: no loops
            if (end < 0) end = at + 2;
            at = to;
            continue;
        }
        if (len > 63 || at + 1 + len > n) return -1;
        if (o + len + 2 > cap) return -1;
        if (o > 0) out[o++] = '.';
        for (int i = 0; i < len; ++i) out[o++] = (char) std::tolower (p[at + 1 + i]);
        out[o] = 0;
        at += 1 + len;
    }
    return end;
}
inline bool eq (const char* a, const char* b)
{
    for (; *a && *b; ++a, ++b) if (std::tolower ((unsigned char) *a) != std::tolower ((unsigned char) *b)) return false;
    return *a == *b;
}
class Out
{
public:
    Out (uint8_t* b, int c) : buf (b), cap (c) {}
    bool ok = true;
    int n = 0;
    void u8 (unsigned v) { if (n + 1 > cap) { ok = false; return; } buf[n++] = (uint8_t) v; }
    void u16 (unsigned v) { u8 (v >> 8); u8 (v); }
    void u32 (uint32_t v) { u16 (v >> 16); u16 (v & 0xffff); }
    void label (const char* s, int len) { if (len > 63) { ok = false; return; } u8 ((unsigned) len); for (int i = 0; i < len; ++i) u8 ((uint8_t) s[i]); }
    // labels: dotted, but the first `whole` characters are one label (an instance name may hold dots / spaces)
    void name (const char* first, const char* rest)
    {
        if (first != nullptr) label (first, (int) std::strlen (first));
        for (const char* s = rest; *s;)
        {
            const char* e = s; while (*e && *e != '.') ++e;
            label (s, (int) (e - s));
            s = *e ? e + 1 : e;
        }
        u8 (0);
    }
    int mark() const { return n; }
    void patch16 (int at, unsigned v) { if (at + 2 <= n) { buf[at] = (uint8_t) (v >> 8); buf[at + 1] = (uint8_t) v; } }
private:
    uint8_t* buf;
    int cap;
};
} // namespace detail

// The records a query asks for (kEnum ... kA); 0 = not for us. qu = a question wants a unicast answer (QU bit).
inline unsigned parseQuery (const uint8_t* p, int n, const Service& s, bool& qu)
{
    qu = false;
    if (n < 12) return 0;
    const unsigned flags = (unsigned) p[2] << 8 | p[3];
    if (flags & 0x8000) return 0;                                 // a response, not a query
    const int qd = p[4] << 8 | p[5];
    int off = 12;
    unsigned want = 0;
    char name[256], inst[128], host[48];
    std::snprintf (inst, sizeof inst, "%s._osc._udp.local", s.instance);
    std::snprintf (host, sizeof host, "%s.local", s.host);
    for (int q = 0; q < qd && q < 32; ++q)
    {
        off = detail::readName (p, n, off, name, sizeof name);
        if (off < 0 || off + 4 > n) return want;
        const unsigned type = (unsigned) p[off] << 8 | p[off + 1];
        if (p[off + 2] & 0x80) qu = true;
        off += 4;
        const bool any = type == tAny;
        if (detail::eq (name, "_services._dns-sd._udp.local") && (any || type == tPtr)) want |= kEnum;
        else if (detail::eq (name, "_osc._udp.local") && (any || type == tPtr)) want |= kPtr | kSrv | kTxt | kA;
        else if (detail::eq (name, inst) && (any || type == tSrv || type == tTxt)) want |= (any || type == tSrv ? (unsigned) (kSrv | kA) : 0u) | (any || type == tTxt ? (unsigned) kTxt : 0u);
        else if (detail::eq (name, host) && (any || type == tA)) want |= kA;
    }
    return want;
}

// A response holding `which` records (ttl 0 = goodbye). Returns its size, 0 = did not fit.
inline int buildResponse (uint8_t* buf, int cap, const Service& s, unsigned which, uint32_t ttl = 120, uint16_t id = 0)
{
    detail::Out o (buf, cap);
    o.u16 (id); o.u16 (0x8400);                                   // response, authoritative
    o.u16 (0);
    const int anAt = o.mark(); o.u16 (0);
    o.u16 (0); o.u16 (0);
    int count = 0;
    const uint32_t longTtl = ttl == 0 ? 0 : 4500;
    char hostName[48]; std::snprintf (hostName, sizeof hostName, "%s.local", s.host);
    auto rr = [&] (uint16_t type, bool flush, uint32_t t) { o.u16 (type); o.u16 (flush ? 0x8001 : 0x0001); o.u32 (t); ++count; };
    if (which & kEnum)
    {
        o.name (nullptr, "_services._dns-sd._udp.local"); rr (tPtr, false, longTtl);
        const int at = o.mark(); o.u16 (0); o.name (nullptr, "_osc._udp.local"); o.patch16 (at, (unsigned) (o.mark() - at - 2));
    }
    if (which & kPtr)
    {
        o.name (nullptr, "_osc._udp.local"); rr (tPtr, false, longTtl);
        const int at = o.mark(); o.u16 (0); o.name (s.instance, "_osc._udp.local"); o.patch16 (at, (unsigned) (o.mark() - at - 2));
    }
    if (which & kSrv)
    {
        o.name (s.instance, "_osc._udp.local"); rr (tSrv, true, ttl);
        const int at = o.mark(); o.u16 (0);
        o.u16 (0); o.u16 (0); o.u16 (s.port); o.name (nullptr, hostName);
        o.patch16 (at, (unsigned) (o.mark() - at - 2));
    }
    if (which & kTxt)
    {
        o.name (s.instance, "_osc._udp.local"); rr (tTxt, true, longTtl);
        const int at = o.mark(); o.u16 (0);
        for (int i = 0; i < s.ntxt; ++i) o.label (s.txt[i], (int) std::strlen (s.txt[i]));
        if (s.ntxt == 0) o.u8 (0);
        o.patch16 (at, (unsigned) (o.mark() - at - 2));
    }
    if (which & kA)
        for (int i = 0; i < s.nip; ++i) { o.name (nullptr, hostName); rr (tA, true, ttl); o.u16 (4); o.u32 (s.ip[i]); }
    o.patch16 (anAt, (unsigned) count);
    return o.ok && count > 0 ? o.n : 0;
}
} // namespace osc::mdns
