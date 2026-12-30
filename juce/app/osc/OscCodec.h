// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [osc] SP16-OSC (docs: the SP16-OSC standard, SPEC.md / ADDRESS_MAP.md): the OSC 1.0 codec. Plain C++, no JUCE, no
// allocation: the Mac tests (tools/osc_test.cpp) and the unit build share it.
//   - parse(): one UDP packet (a message or a bundle, nested at most kMaxDepth deep) -> a callback per message. Every
//     length and string is bounds-checked against the packet: network bytes are untrusted. A malformed element ends
//     the packet (the messages before it were delivered).
//   - Writer: one message into a caller's buffer; Packer: messages into bundles of at most kMaxPacket bytes (SPEC 3.1).
//   - match(): OSC 1.0 address patterns (* ? [abc] [!a-z] {foo,bar}); '*' never crosses a '/'.
#pragma once
#include <cstdint>
#include <cstring>
#include <cmath>

namespace osc
{
constexpr int kMaxPacket = 1400;      // SPEC 3.1: an outgoing UDP packet is never larger (no fragmentation)
constexpr int kMaxIn = 4096;          // the largest packet we read (bigger ones are dropped by the socket layer)
constexpr int kMaxArgs = 16;          // more arguments than this: the rest are ignored (SPEC 4.3: extras ignored)
constexpr int kMaxDepth = 4;          // nested bundles

struct Arg
{
    char tag = 0;                     // i f h d s S b t T F N I
    int32_t i = 0;
    float f = 0.0f;
    int64_t h = 0;
    double d = 0.0;
    uint64_t t = 0;
    const char* s = nullptr; int slen = 0;
    const uint8_t* b = nullptr; int blen = 0;
    // SPEC 4.3 "lenient in": i f h d T F as a number; false for anything else
    bool number (double& out) const
    {
        switch (tag)
        {
            case 'i': out = i; return true;
            case 'f': out = f; return std::isfinite (f);
            case 'h': out = (double) h; return true;
            case 'd': out = d; return std::isfinite (d);
            case 'T': out = 1.0; return true;
            case 'F': out = 0.0; return true;
            default: return false;
        }
    }
};

struct Msg
{
    const char* address = nullptr;
    int nargs = 0;                    // arguments decoded (at most kMaxArgs)
    Arg args[kMaxArgs];
    uint64_t timetag = 1;             // 1 = immediately (a bare message)
    bool num (int k, double& out) const { return k < nargs && args[k].number (out); }
    bool str (int k, const char*& out) const { if (k >= nargs || (args[k].tag != 's' && args[k].tag != 'S')) return false; out = args[k].s; return true; }
    // SPEC 4.4: a trigger fires on any value above 0 or with no argument at all
    bool trigger() const { double v; if (nargs == 0) return true; return num (0, v) && v > 0.0; }
};

enum class Parse { Ok, Empty, BadAddress, BadTags, Truncated, BadBundle, TooDeep, UnknownTag };

namespace detail
{
inline int pad4 (int n) { return (n + 3) & ~3; }
inline uint32_t be32 (const uint8_t* p) { return (uint32_t) p[0] << 24 | (uint32_t) p[1] << 16 | (uint32_t) p[2] << 8 | p[3]; }
inline uint64_t be64 (const uint8_t* p) { return (uint64_t) be32 (p) << 32 | be32 (p + 4); }
// an OSC string at p[0..n): NUL inside the buffer, padded to 4; returns the bytes it takes, 0 = malformed
inline int ostr (const uint8_t* p, int n)
{
    const void* z = std::memchr (p, 0, (size_t) n);
    if (z == nullptr) return 0;
    const int len = (int) ((const uint8_t*) z - p);
    const int used = pad4 (len + 1);
    return used <= n ? used : 0;
}

template <typename F>
Parse message (const uint8_t* p, int n, uint64_t tt, F&& fn)
{
    if (n < 4 || (n & 3) != 0) return Parse::Truncated;
    if (p[0] != '/') return Parse::BadAddress;
    const int a = ostr (p, n);
    if (a == 0) return Parse::BadAddress;
    Msg m;
    m.address = (const char*) p;
    m.timetag = tt;
    int i = a;
    if (i == n) { fn (m); return Parse::Ok; }             // OSC 1.0 allows a message without a type tag string
    if (p[i] != ',') return Parse::BadTags;
    const int tl = ostr (p + i, n - i);
    if (tl == 0) return Parse::BadTags;
    const char* tags = (const char*) p + i + 1;
    i += tl;
    for (const char* t = tags; *t != 0; ++t)
    {
        Arg g; g.tag = *t;
        const int left = n - i;
        switch (*t)
        {
            case 'i': if (left < 4) return Parse::Truncated; g.i = (int32_t) be32 (p + i); i += 4; break;
            case 'f': { if (left < 4) return Parse::Truncated; const uint32_t u = be32 (p + i); std::memcpy (&g.f, &u, 4); i += 4; break; }
            case 'h': if (left < 8) return Parse::Truncated; g.h = (int64_t) be64 (p + i); i += 8; break;
            case 't': if (left < 8) return Parse::Truncated; g.t = be64 (p + i); i += 8; break;
            case 'd': { if (left < 8) return Parse::Truncated; const uint64_t u = be64 (p + i); std::memcpy (&g.d, &u, 8); i += 8; break; }
            case 's': case 'S':
            {
                const int k = left > 0 ? ostr (p + i, left) : 0;
                if (k == 0) return Parse::Truncated;
                g.s = (const char*) p + i; g.slen = (int) std::strlen (g.s); i += k; break;
            }
            case 'b':
            {
                if (left < 4) return Parse::Truncated;
                const int32_t len = (int32_t) be32 (p + i);
                if (len < 0 || len > left - 4 || pad4 (len) > left - 4) return Parse::Truncated;
                g.b = p + i + 4; g.blen = len; i += 4 + pad4 (len); break;
            }
            case 'c': case 'r': case 'm': if (left < 4) return Parse::Truncated; g.i = (int32_t) be32 (p + i); i += 4; break;
            case 'T': case 'F': case 'N': case 'I': break;
            case '[': case ']': continue;                      // arrays: their members are read as plain arguments
            default: return Parse::UnknownTag;                 // we cannot know its size: the rest is unreadable
        }
        if (m.nargs < kMaxArgs) m.args[m.nargs++] = g;
    }
    fn (m);
    return Parse::Ok;
}

template <typename F>
Parse element (const uint8_t* p, int n, uint64_t tt, int depth, F&& fn)
{
    if (n <= 0) return Parse::Empty;
    if (n >= 8 && std::memcmp (p, "#bundle\0", 8) == 0)
    {
        if (depth >= kMaxDepth) return Parse::TooDeep;
        if (n < 16) return Parse::BadBundle;
        const uint64_t inner = be64 (p + 8);
        int i = 16;
        while (i < n)
        {
            if (n - i < 4) return Parse::BadBundle;
            const int32_t len = (int32_t) be32 (p + i);
            i += 4;
            if (len <= 0 || len > n - i || (len & 3) != 0) return Parse::BadBundle;
            const Parse r = element (p + i, len, inner, depth + 1, fn);
            if (r != Parse::Ok) return r;
            i += len;
        }
        return Parse::Ok;
    }
    return message (p, n, tt, fn);
}
} // namespace detail

// One packet; fn (const Msg&) is called per message, in order. The Msg points into `p`: copy what must outlive fn.
template <typename F>
Parse parse (const uint8_t* p, int n, F&& fn)
{
    if (p == nullptr || n <= 0) return Parse::Empty;
    if (n > kMaxIn) return Parse::Truncated;
    return detail::element (p, n, 1, 0, fn);
}

// ---- encoding ---------------------------------------------------------------------------------------------------
class Writer
{
public:
    Writer (uint8_t* buf, int cap) : b (buf), capacity (cap) {}
    // begin a message; tags = the type tags without the comma ("isf"); false = does not fit
    bool begin (const char* address, const char* tags)
    {
        n = 0; ok = true;
        str (address);
        const int tl = (int) std::strlen (tags);
        if (! room (detail::pad4 (tl + 2))) return ok = false;
        b[n++] = ',';
        std::memcpy (b + n, tags, (size_t) tl); n += tl;
        b[n++] = 0;
        while (n & 3) b[n++] = 0;
        return ok;
    }
    Writer& i (int32_t v) { u32 ((uint32_t) v); return *this; }
    Writer& f (float v) { uint32_t u; std::memcpy (&u, &v, 4); u32 (u); return *this; }
    Writer& t (uint64_t v) { u32 ((uint32_t) (v >> 32)); u32 ((uint32_t) v); return *this; }
    Writer& s (const char* v) { str (v != nullptr ? v : ""); return *this; }
    Writer& blob (const uint8_t* p, int len)
    {
        u32 ((uint32_t) len);
        if (! room (detail::pad4 (len))) { ok = false; return *this; }
        if (len > 0) std::memcpy (b + n, p, (size_t) len);
        n += len; while (n & 3) b[n++] = 0;
        return *this;
    }
    int size() const { return ok ? n : 0; }                    // 0 = did not fit
    const uint8_t* data() const { return b; }
private:
    bool room (int k) { return n + k <= capacity; }
    void u32 (uint32_t v)
    {
        if (! room (4)) { ok = false; return; }
        b[n++] = (uint8_t) (v >> 24); b[n++] = (uint8_t) (v >> 16); b[n++] = (uint8_t) (v >> 8); b[n++] = (uint8_t) v;
    }
    void str (const char* v)
    {
        const int l = (int) std::strlen (v);
        if (! room (detail::pad4 (l + 1))) { ok = false; return; }
        std::memcpy (b + n, v, (size_t) l); n += l;
        b[n++] = 0; while (n & 3) b[n++] = 0;
    }
    uint8_t* b;
    int capacity, n = 0;
    bool ok = true;
};

// Messages -> bundles of at most kMaxPacket bytes (SPEC 6.5 packing). One message alone is sent bare. flush(out)
// calls out (const uint8_t*, int) for each finished packet.
class Packer
{
public:
    template <typename Out>
    void add (const uint8_t* m, int len, Out&& out)
    {
        if (len <= 0 || len > kMaxPacket - 20) return;        // never (core strings are <= 63 bytes)
        if (used + 4 + len > kMaxPacket) flush (out);
        if (count == 0) { std::memcpy (buf, "#bundle\0", 8); for (int k = 8; k < 15; ++k) buf[k] = 0; buf[15] = 1; used = 16; firstAt = used; }
        buf[used++] = (uint8_t) (len >> 24); buf[used++] = (uint8_t) (len >> 16); buf[used++] = (uint8_t) (len >> 8); buf[used++] = (uint8_t) len;
        std::memcpy (buf + used, m, (size_t) len); used += len;
        ++count;
    }
    template <typename Out>
    void flush (Out&& out)
    {
        if (count == 1) out (buf + firstAt + 4, used - firstAt - 4);   // one message: bare (no bundle header)
        else if (count > 1) out (buf, used);
        count = 0; used = 0;
    }
    int pending() const { return count; }
private:
    uint8_t buf[kMaxPacket];
    int used = 0, count = 0, firstAt = 0;
};

// ---- address patterns (OSC 1.0) ---------------------------------------------------------------------------------
namespace detail
{
inline bool matchSet (const char*& p, char c)
{
    ++p;                                                       // past '['
    bool neg = false, hit = false;
    if (*p == '!') { neg = true; ++p; }
    while (*p != 0 && *p != ']')
    {
        if (p[1] == '-' && p[2] != 0 && p[2] != ']') { if (c >= p[0] && c <= p[2]) hit = true; p += 3; }
        else { if (c == *p) hit = true; ++p; }
    }
    if (*p == ']') ++p;
    return hit != neg;
}
inline bool matchPart (const char* p, const char* pe, const char* a, const char* ae, int& budget)
{
    if (--budget < 0) return false;                            // a hostile pattern cannot make this run long
    while (p < pe)
    {
        if (*p == '*')
        {
            while (p < pe && *p == '*') ++p;
            if (p == pe) return true;
            for (const char* k = a; k <= ae; ++k) if (matchPart (p, pe, k, ae, budget)) return true;
            return false;
        }
        if (*p == '{')
        {
            const char* close = p; while (close < pe && *close != '}') ++close;
            if (close == pe) return false;
            const char* alt = p + 1;
            while (alt <= close)
            {
                const char* end = alt; while (end < close && *end != ',') ++end;
                const int len = (int) (end - alt);
                if (ae - a >= len && std::memcmp (alt, a, (size_t) len) == 0 && matchPart (close + 1, pe, a + len, ae, budget)) return true;
                alt = end + 1;
            }
            return false;
        }
        if (a == ae) return false;
        if (*p == '?') { ++p; ++a; continue; }
        if (*p == '[') { const char* q = p; if (! matchSet (q, *a)) return false; p = q; ++a; continue; }
        if (*p != *a) return false;
        ++p; ++a;
    }
    return a == ae;
}
} // namespace detail

// true when the OSC address pattern `pat` matches `addr`; parts are matched per '/' (a '*' stays inside its part)
inline bool match (const char* pat, const char* addr)
{
    if (pat == nullptr || addr == nullptr) return false;
    while (true)
    {
        if (*pat != '/' || *addr != '/') return *pat == 0 && *addr == 0;
        ++pat; ++addr;
        const char* pe = pat; while (*pe != 0 && *pe != '/') ++pe;
        const char* ae = addr; while (*ae != 0 && *ae != '/') ++ae;
        int budget = 4000;
        if (! detail::matchPart (pat, pe, addr, ae, budget)) return false;
        pat = pe; addr = ae;
        if (*pat == 0 || *addr == 0) return *pat == 0 && *addr == 0;
    }
}
} // namespace osc
