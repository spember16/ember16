// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [clock] Real date and time, the pure part (no system calls, no JUCE): tested on the Mac by tools/nettime_test.cpp.
//   * time zones: a curated list of POSIX TZ strings (stock has no tz database; the same strings on 6.12, so both
//     kernels behave alike) and our own UTC -> local conversion (no setenv("TZ") while threads run)
//   * the start-time choice: max(system clock, SNVS RTC, last saved time, build-date floor); "synced" only when the
//     RTC holds a time we wrote after an NTP answer earlier in this power cycle (it has no battery: 1970 at power-on)
//   * SNTP (RFC 4330) request / reply, a minimal DNS A query (stock has an empty resolv.conf), the DHCP lease file
//   * the recording stamp texts (BWF bext / RIFF INFO ICRD) from a local time, the RENDER AUDIO take folder name
// NetTime.h does the system side (clock, RTC, kernel time zone for FAT, the network).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace timecore
{
using i64 = long long;

// ---------------------------------------------------------------- civil calendar (proleptic Gregorian, UTC)
inline i64 daysFromCivil (i64 y, int m, int d)               // H. Hinnant's algorithm
{
    y -= m <= 2;
    const i64 era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned) (y - era * 400);
    const unsigned doy = (153u * (unsigned) (m + (m > 2 ? -3 : 9)) + 2u) / 5u + (unsigned) d - 1u;
    const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return era * 146097 + (i64) doe - 719468;
}
inline void civilFromDays (i64 z, int& y, int& m, int& d)
{
    z += 719468;
    const i64 era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = (unsigned) (z - era * 146097);
    const unsigned yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    const unsigned doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    const unsigned mp = (5u * doy + 2u) / 153u;
    d = (int) (doy - (153u * mp + 2u) / 5u + 1u);
    m = (int) (mp < 10 ? mp + 3 : mp - 9);
    y = (int) ((i64) yoe + era * 400 + (m <= 2));
}
inline int weekday (i64 days) { return (int) ((days % 7 + 11) % 7); }   // 0 = Sunday (1970-01-01 was a Thursday)

// ---------------------------------------------------------------- POSIX TZ ("CST6CDT,M3.2.0,M11.1.0")
struct Rule { int month = 0, week = 0, wday = 0, secs = 7200; };      // Mm.w.d[/time]; default time 02:00
struct Tz
{
    int stdOff = 0, dstOff = 0;                                       // seconds EAST of UTC (POSIX writes west)
    bool hasDst = false;
    Rule start, end;
    bool ok = false;
};

namespace detail
{
inline bool name (const char*& p)
{
    if (*p == '<') { const char* e = std::strchr (p, '>'); if (e == nullptr || e - p < 2) return false; p = e + 1; return true; }
    const char* b = p;
    while ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z')) ++p;
    return p - b >= 3;
}
inline bool number (const char*& p, int& v) { if (*p < '0' || *p > '9') return false; v = 0; while (*p >= '0' && *p <= '9') v = v * 10 + (*p++ - '0'); return true; }
inline bool hms (const char*& p, int& secs)                          // [+-]hh[:mm[:ss]]
{
    int sign = 1;
    if (*p == '+') ++p; else if (*p == '-') { sign = -1; ++p; }
    int h = 0, m = 0, s = 0;
    if (! number (p, h)) return false;
    if (*p == ':') { ++p; if (! number (p, m)) return false; if (*p == ':') { ++p; if (! number (p, s)) return false; } }
    secs = sign * (h * 3600 + m * 60 + s);
    return true;
}
inline bool rule (const char*& p, Rule& r)                           // Mm.w.d[/time] only (the list uses no Jn / n forms)
{
    if (*p++ != 'M') return false;
    if (! number (p, r.month) || *p++ != '.' || ! number (p, r.week) || *p++ != '.' || ! number (p, r.wday)) return false;
    if (r.month < 1 || r.month > 12 || r.week < 1 || r.week > 5 || r.wday < 0 || r.wday > 6) return false;
    r.secs = 7200;
    if (*p == '/') { ++p; if (! hms (p, r.secs)) return false; }
    return true;
}
} // namespace detail

inline Tz parseTz (const char* s)
{
    Tz z;
    if (s == nullptr) return z;
    const char* p = s;
    int off = 0;
    if (! detail::name (p) || ! detail::hms (p, off)) return z;
    z.stdOff = -off; z.dstOff = z.stdOff;
    if (*p == 0) { z.ok = true; return z; }
    if (! detail::name (p)) return z;
    z.hasDst = true; z.dstOff = z.stdOff + 3600;
    if (*p != ',' && *p != 0) { if (! detail::hms (p, off)) return z; z.dstOff = -off; }
    if (*p++ != ',' || ! detail::rule (p, z.start) || *p++ != ',' || ! detail::rule (p, z.end) || *p != 0) return z;
    z.ok = true;
    return z;
}

// the day (days since 1970) a rule falls on in `year`
inline i64 ruleDay (int year, const Rule& r)
{
    const i64 first = daysFromCivil (year, r.month, 1);
    i64 d = first + ((r.wday - weekday (first)) % 7 + 7) % 7 + (i64) (r.week - 1) * 7;
    if (r.week == 5)
    {
        const i64 next = r.month == 12 ? daysFromCivil (year + 1, 1, 1) : daysFromCivil (year, r.month + 1, 1);
        while (d >= next) d -= 7;
    }
    return d;
}

// seconds east of UTC at UTC time `t`; dst = summer time is on
inline int offsetAt (const Tz& z, i64 t, bool* dst = nullptr)
{
    if (dst) *dst = false;
    if (! z.hasDst) return z.stdOff;
    int y, m, d;
    civilFromDays ((t + z.stdOff) / 86400 - ((t + z.stdOff) % 86400 < 0), y, m, d);
    // start: local standard time -> UTC; end: local summer time -> UTC
    const i64 s = ruleDay (y, z.start) * 86400 + z.start.secs - z.stdOff;
    const i64 e = ruleDay (y, z.end) * 86400 + z.end.secs - z.dstOff;
    const bool on = s < e ? (t >= s && t < e) : (t < e || t >= s);      // southern zones: the summer spans new year
    if (dst) *dst = on;
    return on ? z.dstOff : z.stdOff;
}

struct Local { int year = 1970, month = 1, day = 1, hour = 0, minute = 0, second = 0; int offset = 0; bool dst = false; };
inline Local toLocal (const Tz& z, i64 t)
{
    Local l;
    l.offset = offsetAt (z, t, &l.dst);
    const i64 lt = t + l.offset;
    i64 days = lt / 86400, sec = lt % 86400;
    if (sec < 0) { sec += 86400; --days; }
    civilFromDays (days, l.year, l.month, l.day);
    l.hour = (int) (sec / 3600); l.minute = (int) (sec / 60 % 60); l.second = (int) (sec % 60);
    return l;
}

// ---------------------------------------------------------------- the curated zone list (UTILITY > SYSTEM > TIME ZONE)
struct Zone { const char* id; const char* label; const char* posix; };
inline const std::vector<Zone>& zones()
{
    // US first (the default is US Central), then by UTC offset. Labels: CAPS, short enough for the UTILITY value column.
    static const std::vector<Zone> z = {
        { "America/Chicago",     "US CENTRAL (CHICAGO)",    "CST6CDT,M3.2.0,M11.1.0" },
        { "America/New_York",    "US EASTERN (NEW YORK)",   "EST5EDT,M3.2.0,M11.1.0" },
        { "America/Denver",      "US MOUNTAIN (DENVER)",    "MST7MDT,M3.2.0,M11.1.0" },
        { "America/Phoenix",     "US ARIZONA (PHOENIX)",    "MST7" },
        { "America/Los_Angeles", "US PACIFIC (LOS ANGELES)", "PST8PDT,M3.2.0,M11.1.0" },
        { "America/Anchorage",   "US ALASKA (ANCHORAGE)",   "AKST9AKDT,M3.2.0,M11.1.0" },
        { "Pacific/Honolulu",    "US HAWAII (HONOLULU)",    "HST10" },
        { "America/Halifax",     "ATLANTIC (HALIFAX)",      "AST4ADT,M3.2.0,M11.1.0" },
        { "America/Mexico_City", "MEXICO CITY",             "CST6" },
        { "America/Sao_Paulo",   "SAO PAULO",               "<-03>3" },
        { "UTC",                 "UTC",                     "UTC0" },
        { "Europe/London",       "LONDON",                  "GMT0BST,M3.5.0/1,M10.5.0" },
        { "Europe/Berlin",       "CENTRAL EUROPE (BERLIN)", "CET-1CEST,M3.5.0,M10.5.0/3" },
        { "Africa/Lagos",        "WEST AFRICA (LAGOS)",     "WAT-1" },
        { "Europe/Athens",       "EASTERN EUROPE (ATHENS)", "EET-2EEST,M3.5.0/3,M10.5.0/4" },
        { "Africa/Johannesburg", "JOHANNESBURG",            "SAST-2" },
        { "Europe/Moscow",       "MOSCOW",                  "MSK-3" },
        { "Asia/Dubai",          "DUBAI",                   "<+04>-4" },
        { "Asia/Kolkata",        "INDIA",                   "IST-5:30" },
        { "Asia/Bangkok",        "BANGKOK / JAKARTA",       "<+07>-7" },
        { "Asia/Shanghai",       "CHINA / SINGAPORE",       "CST-8" },
        { "Asia/Tokyo",          "JAPAN / KOREA",           "JST-9" },
        { "Australia/Sydney",    "SYDNEY / MELBOURNE",      "AEST-10AEDT,M10.1.0,M4.1.0/3" },
        { "Pacific/Auckland",    "NEW ZEALAND",             "NZST-12NZDT,M9.5.0,M4.1.0/3" },
    };
    return z;
}
inline int zoneIndex (const std::string& id)
{
    for (size_t i = 0; i < zones().size(); ++i) if (id == zones()[i].id) return (int) i;
    return 0;                                                          // unknown / missing: US Central (the default)
}

// ---------------------------------------------------------------- the start-time choice
enum class Trust { Unknown, Estimated, Synced };
struct StartIn
{
    i64 sys = 0;        // the system clock now (stock boots it at 2016-01-01, 6.12 at 1970)
    i64 rtc = -1;       // the SNVS RTC (UTC), -1 = unreadable
    i64 saved = -1;     // the last saved time (data folder), -1 = none
    i64 floor = 0;      // the build date: no real time is earlier
    bool bootSynced = false;   // /tmp says NTP answered earlier in this boot (an app restart)
};
struct StartOut { i64 now = 0; bool step = false; Trust trust = Trust::Unknown; const char* source = "none"; };
inline StartOut chooseStart (const StartIn& in)
{
    StartOut o;
    o.now = in.sys; o.source = "system";
    if (in.rtc > o.now) { o.now = in.rtc; o.source = "rtc"; }
    if (in.saved > o.now) { o.now = in.saved; o.source = "saved"; }
    if (in.floor > o.now) { o.now = in.floor; o.source = "build date"; }
    o.step = o.now > in.sys + 1;                                       // never backwards
    // trusted: the clock runs on from a time NTP gave (same boot), or the RTC (no battery: it only holds a real time
    // when we wrote it after an NTP answer in this power cycle) is at / after the last saved time and the build date
    if (in.bootSynced && in.sys >= in.floor && (in.saved < 0 || in.sys + 60 >= in.saved)) { o.trust = Trust::Synced; o.source = "ntp (this boot)"; o.now = in.sys > o.now ? in.sys : o.now; }
    else if (in.rtc >= in.floor && (in.saved < 0 || in.rtc + 60 >= in.saved)) { o.trust = Trust::Synced; o.source = "rtc"; }
    else if (in.saved >= in.floor || o.now >= in.floor) o.trust = Trust::Estimated;
    return o;
}
// an NTP answer is believed only inside [floor, floor + 30 years] (a broken / hostile server cannot fling the clock)
inline bool plausible (i64 t, i64 floor) { return t >= floor && t < floor + 30LL * 365 * 86400; }

// ---------------------------------------------------------------- SNTP
constexpr i64 kNtpEpoch = 2208988800LL;                               // 1900 -> 1970
inline void putTs (uint8_t* p, double unix)
{
    const double n = unix + (double) kNtpEpoch;
    const uint32_t s = (uint32_t) (uint64_t) n, f = (uint32_t) ((n - (double) (uint64_t) n) * 4294967296.0);
    p[0] = (uint8_t) (s >> 24); p[1] = (uint8_t) (s >> 16); p[2] = (uint8_t) (s >> 8); p[3] = (uint8_t) s;
    p[4] = (uint8_t) (f >> 24); p[5] = (uint8_t) (f >> 16); p[6] = (uint8_t) (f >> 8); p[7] = (uint8_t) f;
}
inline double getTs (const uint8_t* p)
{
    const uint32_t s = (uint32_t) p[0] << 24 | (uint32_t) p[1] << 16 | (uint32_t) p[2] << 8 | p[3];
    const uint32_t f = (uint32_t) p[4] << 24 | (uint32_t) p[5] << 16 | (uint32_t) p[6] << 8 | p[7];
    i64 secs = (i64) s - kNtpEpoch;
    if (s < 0x80000000u) secs += 4294967296LL;                         // era 1 (from 2036)
    return (double) secs + f / 4294967296.0;
}
// client request (version 4, mode 3); the transmit stamp = t1 so the reply's originate stamp can be checked
inline void ntpRequest (uint8_t out[48], double t1) { std::memset (out, 0, 48); out[0] = 0x23; putTs (out + 40, t1); }
struct NtpResult { bool ok = false; double offset = 0, delay = 0; int stratum = 0; std::string why; };
// t1 = our send time, t4 = our receive time (both on the clock being corrected)
inline NtpResult ntpParse (const uint8_t* b, size_t n, double t1, double t4)
{
    NtpResult r;
    if (n < 48) { r.why = "short reply"; return r; }
    const int li = b[0] >> 6, vn = (b[0] >> 3) & 7, mode = b[0] & 7;
    r.stratum = b[1];
    if (mode != 4 && mode != 5) { r.why = "not a server reply"; return r; }
    if (vn < 1 || vn > 4) { r.why = "bad version"; return r; }
    if (li == 3 || r.stratum == 0 || r.stratum > 15) { r.why = "server not synchronised"; return r; }
    const double org = getTs (b + 24), t2 = getTs (b + 32), t3 = getTs (b + 40);
    if (std::fabs (org - t1) > 1e-3) { r.why = "reply does not match the request"; return r; }
    if (b[40] == 0 && b[41] == 0 && b[42] == 0 && b[43] == 0) { r.why = "no transmit time"; return r; }
    r.offset = ((t2 - t1) + (t3 - t4)) / 2.0;
    r.delay = (t4 - t1) - (t3 - t2);
    r.ok = true;
    return r;
}

// ---------------------------------------------------------------- DNS (one A question, recursion desired)
inline std::vector<uint8_t> dnsQuery (uint16_t id, const std::string& host)
{
    std::vector<uint8_t> q = { (uint8_t) (id >> 8), (uint8_t) id, 0x01, 0x00, 0, 1, 0, 0, 0, 0, 0, 0 };
    size_t at = 0;
    while (at <= host.size())
    {
        size_t dot = host.find ('.', at);
        if (dot == std::string::npos) dot = host.size();
        const size_t len = dot - at;
        if (len == 0 || len > 63) return {};
        q.push_back ((uint8_t) len);
        q.insert (q.end(), host.begin() + (long) at, host.begin() + (long) dot);
        at = dot + 1;
    }
    q.push_back (0);
    q.push_back (0); q.push_back (1); q.push_back (0); q.push_back (1);   // type A, class IN
    return q;
}
// the first A record of a reply to `id`, "a.b.c.d"; "" = none
inline std::string dnsFirstA (const uint8_t* b, size_t n, uint16_t id)
{
    if (n < 12 || b[0] != (uint8_t) (id >> 8) || b[1] != (uint8_t) id || ! (b[2] & 0x80) || (b[3] & 0x0f) != 0) return {};
    const int qd = b[4] << 8 | b[5], an = b[6] << 8 | b[7];
    size_t p = 12;
    auto skipName = [&] () -> bool
    {
        while (p < n)
        {
            const uint8_t l = b[p];
            if (l == 0) { ++p; return true; }
            if ((l & 0xc0) == 0xc0) { p += 2; return p <= n; }
            p += 1 + l;
        }
        return false;
    };
    for (int i = 0; i < qd; ++i) { if (! skipName()) return {}; p += 4; }
    for (int i = 0; i < an && p < n; ++i)
    {
        if (! skipName() || p + 10 > n) return {};
        const int type = b[p] << 8 | b[p + 1], cls = b[p + 2] << 8 | b[p + 3], rdlen = b[p + 8] << 8 | b[p + 9];
        p += 10;
        if (p + (size_t) rdlen > n) return {};
        if (type == 1 && cls == 1 && rdlen == 4)
        {
            char s[20]; std::snprintf (s, sizeof s, "%d.%d.%d.%d", b[p], b[p + 1], b[p + 2], b[p + 3]);
            return s;
        }
        p += (size_t) rdlen;
    }
    return {};
}

// ---------------------------------------------------------------- the DHCP lease (written by our udhcpc script)
// lines "router=a b", "ntpsrv=a b", "dns=a b", "ip=a" (udhcpc's variables, space-separated lists)
struct Lease { std::vector<std::string> router, ntp, dns; std::string ip; };
inline std::vector<std::string> words (const std::string& s)
{
    std::vector<std::string> w; std::string cur;
    for (char c : s) { if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ',') { if (! cur.empty()) w.push_back (cur); cur.clear(); } else cur += c; }
    if (! cur.empty()) w.push_back (cur);
    return w;
}
inline Lease parseLease (const std::string& text)
{
    Lease l; size_t at = 0;
    while (at < text.size())
    {
        size_t e = text.find ('\n', at); if (e == std::string::npos) e = text.size();
        const std::string line = text.substr (at, e - at); at = e + 1;
        const size_t eq = line.find ('=');
        if (eq == std::string::npos) continue;
        const std::string k = line.substr (0, eq), v = line.substr (eq + 1);
        if (k == "router") l.router = words (v); else if (k == "ntpsrv") l.ntp = words (v);
        else if (k == "dns") l.dns = words (v); else if (k == "ip") { auto w = words (v); if (! w.empty()) l.ip = w[0]; }
    }
    return l;
}
// /proc/net/route: the default route's gateway "a.b.c.d" ("" = none)
inline std::string defaultGateway (const std::string& procNetRoute)
{
    size_t at = procNetRoute.find ('\n');
    while (at != std::string::npos && at < procNetRoute.size())
    {
        size_t e = procNetRoute.find ('\n', at + 1); if (e == std::string::npos) e = procNetRoute.size();
        const auto w = words (procNetRoute.substr (at + 1, e - at - 1)); at = e;
        if (w.size() < 3 || w[1] != "00000000") continue;
        const unsigned long g = std::strtoul (w[2].c_str(), nullptr, 16);
        if (g == 0) continue;
        char s[20]; std::snprintf (s, sizeof s, "%lu.%lu.%lu.%lu", g & 255, g >> 8 & 255, g >> 16 & 255, g >> 24 & 255);   // little-endian hex
        return s;
    }
    return {};
}

// ---------------------------------------------------------------- which servers, in which order
enum class Mode { Auto = 0, RouterOnly = 1, Off = 2 };
inline const char* modeName (int m) { static const char* n[3] = { "AUTO", "ROUTER ONLY", "OFF" }; return n[m < 0 || m > 2 ? 0 : m]; }
struct Candidate { std::string host, source; };
// privacy order: the DHCP-announced NTP servers (option 42), the router, then (AUTO only) the public pool
inline std::vector<Candidate> candidates (const Lease& l, const std::string& gateway, Mode m)
{
    std::vector<Candidate> c;
    if (m == Mode::Off) return c;
    auto add = [&c] (const std::string& h, const char* src) { if (h.empty()) return; for (auto& x : c) if (x.host == h) return; c.push_back ({ h, src }); };
    for (auto& h : l.ntp) add (h, "dhcp ntp server");
    for (auto& h : l.router) add (h, "router");
    add (gateway, "router");
    if (m == Mode::Auto) add ("pool.ntp.org", "pool.ntp.org");
    return c;
}

// ---------------------------------------------------------------- recording stamps
// BWF bext OriginationDate "yyyy-mm-dd", OriginationTime "hh:mm:ss"; RIFF INFO ICRD "yyyy-mm-dd hh:mm:ss";
// TimeReference = samples since local midnight at the start (the BWF convention DAWs use to place a take)
inline std::string dateText (const Local& l) { char s[32]; std::snprintf (s, sizeof s, "%04d-%02d-%02d", l.year, l.month, l.day); return s; }
inline std::string timeText (const Local& l) { char s[32]; std::snprintf (s, sizeof s, "%02d:%02d:%02d", l.hour, l.minute, l.second); return s; }
inline i64 samplesSinceMidnight (const Local& l, double rate) { return (i64) ((l.hour * 3600 + l.minute * 60 + l.second) * rate); }
inline std::string hhmm (const Local& l) { char s[16]; std::snprintf (s, sizeof s, "%02d:%02d", l.hour, l.minute); return s; }

// ---------------------------------------------------------------- [renderdir] one folder per RENDER AUDIO take
// Real time (NTP this power cycle): "2026-12-19_1432", then "_2", "_3" for more renders in the same minute.
// Estimated / unknown time: "Render_0007" = the highest Render_NNNN already there + 1 (a deleted take's number is not
// reused), so a wrong date never ends up in a folder name (backlog 47). `existing` = the names already in the folder.
inline std::string renderFolder (bool real, const Local& l, const std::vector<std::string>& existing)
{
    auto has = [&existing] (const std::string& n) { for (auto& e : existing) if (e == n) return true; return false; };
    if (real)
    {
        char b[32]; std::snprintf (b, sizeof b, "%04d-%02d-%02d_%02d%02d", l.year, l.month, l.day, l.hour, l.minute);
        if (! has (b)) return b;
        for (int i = 2;; ++i) { const std::string n = std::string (b) + "_" + std::to_string (i); if (! has (n)) return n; }
    }
    long top = 0;
    for (auto& e : existing)
    {
        if (e.size() < 8 || e.compare (0, 7, "Render_") != 0) continue;
        bool digits = true; for (size_t i = 7; i < e.size(); ++i) digits = digits && e[i] >= '0' && e[i] <= '9';
        if (digits && e.size() <= 16) top = std::max (top, std::strtol (e.c_str() + 7, nullptr, 10));
    }
    char b[32]; std::snprintf (b, sizeof b, "Render_%04ld", top + 1);
    return b;
}
} // namespace timecore
