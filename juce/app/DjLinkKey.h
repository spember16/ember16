// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [djkey] PRO DJ LINK key follow (user 2026-12-14): the master player's track key becomes the MASTER KEY.
// Written from Deep Symmetry's protocol documentation only (djl-analysis.deepsymmetry.org: startup.html, vcdj.html,
// track_metadata.html), no Beat Link code. Plain C++ (no JUCE) so the Mac tests can feed it bytes.
//
// Two ways to the key:
//   * CDJ-3000 status packets (0x200 bytes) carry it: 0x15C note, 0x15D 00 minor / 01 major, 0x15E accidental
//     (00 natural, 01 sharp, FF flat; 0x64 = the tempo slider moved it outside a key) - already counting the slider
//     when MASTER TEMPO is off (0x158), before KEY SHIFT. The documented table (vcdj.html, 24 rows): major note = semitones
//     above C (00 01 00 = C .. 0B 01 00 = B), minor note = semitones above A (00 00 00 = Am, 03 00 00 = Cm .. 0B 00 FF =
//     Abm); the accidental only says how the name is spelt. UNVERIFIED against a real player - the raw bytes are logged.
//   * older players (nexus, nexus 2, XDJ): ask the player's database server (dbserver, TCP 12523 -> port) for the
//     rekordbox track's metadata; the KEY item (type 0x0F) carries the key as text. The documentation says the asking
//     number D must be a real player number (1-4, 1-6 with CDJ-3000s) present on the network and not the player asked.
// To get status packets at all we send keep-alives on UDP 50000 (every 1.5 s) as a device of our own (number 7 up,
// never one in use). Nothing is sent unless KEY SOURCE = PRO DJ LINK.
#pragma once
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <string>
#include <vector>

namespace djkey
{
static const uint8_t kMagic[10] = { 0x51, 0x73, 0x70, 0x74, 0x31, 0x57, 0x6d, 0x4a, 0x4f, 0x4c };   // "Qspt1WmJOL"
inline uint32_t be32 (const uint8_t* p) { return (uint32_t) p[0] << 24 | (uint32_t) p[1] << 16 | (uint32_t) p[2] << 8 | p[3]; }
inline uint16_t be16 (const uint8_t* p) { return (uint16_t) (p[0] << 8 | p[1]); }
inline void put32 (uint8_t* p, uint32_t v) { p[0] = (uint8_t) (v >> 24); p[1] = (uint8_t) (v >> 16); p[2] = (uint8_t) (v >> 8); p[3] = (uint8_t) v; }

struct Key { int root = -1; bool minor = true; bool on() const { return root >= 0; } };   // as mkey::Key (root 0 = C)

// ---- keep-alive (UDP 50000, type 0x06, 0x36 bytes) ----------------------------------------------------------------
//   0x00 magic  0x0a 06  0x0b 00  0x0c name (20, NUL padded)  0x20 01  0x21 02  0x22 length 0x0036  0x24 D
//   0x25 01 (not first on the network)  0x26 MAC  0x2c IP  0x30 peers  0x34 01 (CDJ)  0x35 00
constexpr int kKeepAliveLen = 0x36;
inline void buildKeepAlive (uint8_t* p, int device, const char* name, const uint8_t mac[6], const uint8_t ip[4], int peers)
{
    std::memset (p, 0, kKeepAliveLen);
    std::memcpy (p, kMagic, 10);
    p[0x0a] = 0x06;
    std::strncpy ((char*) p + 0x0c, name, 20);
    p[0x20] = 0x01; p[0x21] = 0x02; p[0x22] = 0x00; p[0x23] = kKeepAliveLen;
    p[0x24] = (uint8_t) device; p[0x25] = 0x01;
    std::memcpy (p + 0x26, mac, 6); std::memcpy (p + 0x2c, ip, 4);
    p[0x30] = (uint8_t) (peers < 1 ? 1 : peers > 255 ? 255 : peers);
    p[0x34] = 0x01; p[0x35] = 0x00;
}
struct Announce { int device = 0; uint8_t ip[4] {}; char name[21] {}; int kind = 0; };
inline bool parseKeepAlive (const uint8_t* p, size_t n, Announce& a)
{
    if (n < 0x30 || std::memcmp (p, kMagic, 10) != 0 || p[0x0a] != 0x06) return false;
    a.device = p[0x24]; std::memcpy (a.ip, p + 0x2c, 4);
    std::memcpy (a.name, p + 0x0c, 20); a.name[20] = 0;
    a.kind = n > 0x34 ? p[0x34] : 0;
    return true;
}

// ---- CDJ status (UDP 50002, type 0x0a) ----------------------------------------------------------------------------
struct Status
{
    int device = 0, srcPlayer = 0, slot = 0, trackType = 0, flags = 0, bpm100 = 0, len = 0;
    uint32_t rbid = 0, pitch = 0x100000;
    bool master = false, playing = false;
    int masterTempo = -1;                    // -1 unknown (packet too short)
    bool keyKnown = false, keyOutside = false;
    uint8_t keyRaw[3] {};
    Key key;
};
// the documented key bytes -> a key (see the top); false for no key / outside a key / values out of range
inline bool keyFromStatusBytes (const uint8_t b[3], Key& k)
{
    if (b[2] == 0x64 || b[0] > 11 || b[1] > 1) return false;
    k.minor = b[1] == 0;
    k.root = k.minor ? (b[0] + 9) % 12 : b[0];                     // minor counts from A, major from C
    return true;
}
inline bool parseStatus (const uint8_t* p, size_t n, Status& s)
{
    if (n < 0x30 || std::memcmp (p, kMagic, 10) != 0 || p[0x0a] != 0x0a) return false;
    s = {};
    s.len = (int) n;
    s.device = p[0x21]; s.srcPlayer = p[0x28]; s.slot = p[0x29]; s.trackType = p[0x2a]; s.rbid = be32 (p + 0x2c);
    if (n > 0x89) { s.flags = p[0x89]; s.master = (s.flags & 0x20) != 0; s.playing = (s.flags & 0x40) != 0; }
    if (n > 0x8f) s.pitch = be32 (p + 0x8c);
    if (n > 0x93) s.bpm100 = be16 (p + 0x92);
    if (n > 0x158) s.masterTempo = p[0x158];
    if (n > 0x15e)
    {
        std::memcpy (s.keyRaw, p + 0x15c, 3);
        s.keyOutside = s.keyRaw[2] == 0x64;
        s.keyKnown = keyFromStatusBytes (s.keyRaw, s.key);
    }
    return true;
}

// ---- key text (rekordbox KEY item; format not documented): "Am", "F#m", "Bbm", "C", "Ebmin", "A minor", "8A",
//      Open Key "1m" / "1d", unicode sharp / flat ----------------------------------------------------------------------
inline Key keyFromText (const std::string& in)
{
    std::string s;
    for (size_t i = 0; i < in.size(); ++i)
    {
        const unsigned char c = (unsigned char) in[i];
        if (c == 0xe2 && i + 2 < in.size() && (unsigned char) in[i + 1] == 0x99)          // U+266D flat, U+266F sharp
        {
            const unsigned char d = (unsigned char) in[i + 2];
            if (d == 0xad) s += 'b'; else if (d == 0xaf) s += '#';
            i += 2; continue;
        }
        if (c != ' ') s += (char) c;
    }
    Key k;
    if (s.empty()) return k;
    if (s[0] >= '0' && s[0] <= '9')                                                    // Camelot / Open Key
    {
        int num = 0; size_t i = 0;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9' && i < 2) num = num * 10 + (s[i++] - '0');
        if (num < 1 || num > 12 || i + 1 != s.size()) return k;
        const char t = s[i];
        int major;                                                                     // major key's root, C = 0
        bool minor;
        if (t == 'A' || t == 'a' || t == 'B' || t == 'b') { minor = t == 'A' || t == 'a'; major = (7 * (num - 8) % 12 + 12) % 12; }   // Camelot 8B = C
        else if (t == 'd' || t == 'm') { minor = t == 'm'; major = (7 * (num - 1) % 12 + 12) % 12; }                                  // Open Key 1d = C
        else return k;
        k.minor = minor; k.root = minor ? (major + 9) % 12 : major;
        return k;
    }
    static const int letter[7] = { 9, 11, 0, 2, 4, 5, 7 };                             // A B C D E F G
    char L = s[0];
    if (L >= 'a' && L <= 'g') L = (char) (L - 32);
    if (L < 'A' || L > 'G') return k;
    int root = letter[L - 'A'];
    size_t i = 1;
    if (i < s.size() && s[i] == '#') { ++root; ++i; }
    else if (i < s.size() && s[i] == 'b' && ! (i + 1 < s.size() && s[i + 1] == 'm' && false)) { --root; ++i; }
    std::string rest = s.substr (i);
    for (auto& c : rest) if (c >= 'A' && c <= 'Z') c = (char) (c + 32);
    bool minor;
    if (rest.empty() || rest == "maj" || rest == "major" || rest == "M") minor = false;
    else if (rest == "m" || rest == "min" || rest == "minor") minor = true;
    else return k;
    k.root = (root % 12 + 12) % 12; k.minor = minor;
    return k;
}

// ---- dbserver messages ---------------------------------------------------------------------------------------------
// fields: 0f n1 | 10 n2 | 11 n4 | 14 len4 bytes | 26 len4(UTF-16 units incl. NUL) UTF-16BE. A message: 11 872349ae,
// 11 txid, 10 type, 0f argc, 14 0000000c + 12 arg tags (06 number, 02 string, 03 blob), then the args.
constexpr uint32_t kMsgMagic = 0x872349ae;
struct Arg { int tag = 0; uint32_t num = 0; std::string str; std::vector<uint8_t> blob; };
struct Msg { uint32_t txid = 0; int type = 0; std::vector<Arg> args; };

inline void addNum4 (std::vector<uint8_t>& b, uint32_t v) { b.push_back (0x11); uint8_t t[4]; put32 (t, v); b.insert (b.end(), t, t + 4); }
inline std::vector<uint8_t> encode (uint32_t txid, int type, const std::vector<uint32_t>& nums)
{
    std::vector<uint8_t> b;
    addNum4 (b, kMsgMagic); addNum4 (b, txid);
    b.push_back (0x10); b.push_back ((uint8_t) (type >> 8)); b.push_back ((uint8_t) type);
    b.push_back (0x0f); b.push_back ((uint8_t) nums.size());
    b.push_back (0x14); b.push_back (0); b.push_back (0); b.push_back (0); b.push_back (12);
    for (int i = 0; i < 12; ++i) b.push_back (i < (int) nums.size() ? 0x06 : 0x00);
    for (auto v : nums) addNum4 (b, v);
    return b;
}
// one field at p (n bytes left): its size, 0 = incomplete, -1 = not a field
inline long fieldAt (const uint8_t* p, size_t n, Arg& a)
{
    if (n < 1) return 0;
    a = {}; a.tag = p[0];
    switch (p[0])
    {
        case 0x0f: if (n < 2) return 0; a.num = p[1]; return 2;
        case 0x10: if (n < 3) return 0; a.num = be16 (p + 1); return 3;
        case 0x11: if (n < 5) return 0; a.num = be32 (p + 1); return 5;
        case 0x14:
        {
            if (n < 5) return 0;
            const uint32_t len = be32 (p + 1);
            if (len > 1u << 20) return -1;
            if (n < 5 + (size_t) len) return 0;
            a.blob.assign (p + 5, p + 5 + len); return 5 + (long) len;
        }
        case 0x26:
        {
            if (n < 5) return 0;
            const uint32_t units = be32 (p + 1);
            if (units > 1u << 16) return -1;
            if (n < 5 + 2 * (size_t) units) return 0;
            for (uint32_t i = 0; i < units; ++i)                                     // UTF-16BE -> UTF-8 (BMP)
            {
                const unsigned c = be16 (p + 5 + 2 * i);
                if (c == 0) break;
                if (c < 0x80) a.str += (char) c;
                else if (c < 0x800) { a.str += (char) (0xc0 | c >> 6); a.str += (char) (0x80 | (c & 63)); }
                else { a.str += (char) (0xe0 | c >> 12); a.str += (char) (0x80 | (c >> 6 & 63)); a.str += (char) (0x80 | (c & 63)); }
            }
            return 5 + 2 * (long) units;
        }
        default: return -1;
    }
}
// one whole message from the front of buf: bytes used, 0 = need more, -1 = garbage
inline long parseMsg (const uint8_t* p, size_t n, Msg& m)
{
    Arg f; size_t at = 0; long k;
    auto next = [&] () -> long { k = fieldAt (p + at, n - at, f); if (k > 0) at += (size_t) k; return k; };
    if ((k = next()) <= 0) return k;
    if (f.tag != 0x11 || f.num != kMsgMagic) return -1;
    if ((k = next()) <= 0) return k; m.txid = f.num;
    if ((k = next()) <= 0) return k; m.type = (int) f.num;
    if ((k = next()) <= 0) return k;
    const int argc = (int) f.num;
    if ((k = next()) <= 0) return k;                                                     // the tag blob
    m.args.clear();
    for (int i = 0; i < argc; ++i)
    {
        if ((k = next()) <= 0) return k;
        m.args.push_back (f);
    }
    return (long) at;
}
// a query's DMST argument: D asking player, M menu (1 = data), S slot, T track type
inline uint32_t dmst (int d, int slot, int type) { return (uint32_t) d << 24 | 1u << 16 | (uint32_t) slot << 8 | (uint32_t) type; }
// the asking number for a dbserver query of player `target`. Documentation (track_metadata.html): "a valid player number
// between 1 and 4, ... actually present on the network, must not be the same player that you are contacting ..., and
// must not belong to a (different) player that has connected to that player via Link and loaded a track from it".
// present[1..4] = seen recently, linked[1..4] = its loaded track comes from `target`. 0 = none possible (not followed).
inline int askingNumber (int ourNumber, int target, const bool present[5], const bool linked[5])
{
    if (ourNumber >= 1 && ourNumber <= 4 && ourNumber != target) return ourNumber;
    for (int d = 1; d <= 4; ++d) if (present[d] && d != target && ! linked[d]) return d;
    return 0;
}
// the polite goodbye: magic, TxID FFFFFFFE, type 0100 - no arg count, no tags (track_metadata.html's diagram)
inline std::vector<uint8_t> teardown() { return { 0x11, 0x87, 0x23, 0x49, 0xae, 0x11, 0xff, 0xff, 0xff, 0xfe, 0x10, 0x01, 0x00 }; }
// the KEY / TITLE items out of a 4101 menu item (arg 7 = type, masked to 16 bits; arg 4 = label text)
inline bool menuItem (const Msg& m, int& itemType, std::string& label)
{
    if (m.type != 0x4101 || m.args.size() < 7) return false;
    itemType = (int) (m.args[6].num & 0xffff); label = m.args[3].str;
    return true;
}
}
