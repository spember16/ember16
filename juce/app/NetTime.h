// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [clock] Real date and time on the unit (both kernels; TimeCore.h holds the pure rules, tools/nettime_test.cpp tests both).
//
// At start (initialise, before the audio threads): the clock is set to max(system clock, SNVS RTC, the last saved time,
// the build date), so dates never go backwards; it counts as "estimated" until NTP answers. The SNVS RTC has no
// battery (1970 at power-on); we write it after every NTP answer, so it keeps the real time over an app restart, a
// warm restart or a kexec while powered.
//
// A worker thread (nice 19, pinned to core 0 = the UI core, never the audio cores; it never blocks the UI or audio):
//   1. waits for eth0 (carrier + an IPv4 address). Stock with no address yet (or the boot's fixed 192.168.1.103) and
//      no network watcher: asks DHCP once itself (as NETWORK AUDIO does);
//   2. reads the DHCP lease: a one-shot `udhcpc -q -O ntpsrv` whose script only writes /tmp/sp16_lease (stock's
//      scripts and 6.12's init keep neither option 42 nor the router);
//   3. asks, in this order: the lease's NTP servers (option 42), the router, then (NETWORK TIME AUTO only)
//      pool.ntp.org. stock has no default route and an empty resolv.conf: the pool name is looked up at the lease's DNS
//      server and reached through a host route via the router for that one exchange (the default route is never
//      touched: NETWORK AUDIO relies on there being none);
//   4. steps the clock, writes the RTC, logs source + step; again every 6 h, retries with back-off when it fails.
// The last known time is saved to the data folder every 10 min and at a clean exit (sp16app_time.txt, tmp + rename).
//
// FAT file times: neither kernel mounts the FAT volumes with tz= / time_offset= (stock: rw,noatime,fmask=0000,
// dmask=0000,allow_utime=0022,codepage=cp437,iocharset=iso8859-1,shortname=mixed,usefree,utf8,errors=remount-ro;
// 6.12: rw,noatime,umask=022), so vfat converts with the kernel's time zone (sys_tz), 0 = UTC unless set: a Mac / PC
// reads FAT times as local time, so we set sys_tz to the chosen zone's current offset (and again when summer time
// starts / ends). Both kernels warp the clock by the offset on a boot's first tz-only settimeofday (3.0 warp_clock,
// 6.12 timekeeping_warp_clock: seen on 6.12 as +6 h); the first call passes the time too (raw syscall: newer glibc
// refuses tv + tz together), and a jump that happens anyway is undone.
#pragma once
#include "TimeCore.h"
#include "Log.h"
#include "../../src/plat/plat_storage.h"   // PLAT_DATA_DIR
#include <JuceHeader.h>
#include <condition_variable>
#include <pthread.h>
#include <signal.h>
#include <sys/wait.h>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <ctime>
#include <fcntl.h>
#include <mutex>
#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <thread>
#include <unistd.h>
#include <unordered_map>
#ifdef __linux__
#include <ifaddrs.h>
#include <linux/rtc.h>
#include <sched.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/utsname.h>
#endif

namespace nettime
{
using timecore::i64;

inline double wallNow() { struct timeval tv; ::gettimeofday (&tv, nullptr); return (double) tv.tv_sec + tv.tv_usec / 1e6; }
inline double monoNow() { struct timespec ts; ::clock_gettime (CLOCK_MONOTONIC, &ts); return (double) ts.tv_sec + ts.tv_nsec / 1e9; }
// a monotonic stamp -> wall time now (an NTP step between the stamp and now cannot make a 2016 date)
inline double wallAt (double mono) { return wallNow() - (monoNow() - mono); }

// the build date, 00:00 UTC (no real time is earlier)
inline i64 buildFloor()
{
    static const char* mon = "JanFebMarAprMayJunJulAugSepOctNovDec";
    const char* d = __DATE__;                                          // "Dec 19 2026"
    int m = 1;
    for (int i = 0; i < 12; ++i) if (std::strncmp (mon + i * 3, d, 3) == 0) m = i + 1;
    return timecore::daysFromCivil (std::atoi (d + 7), m, std::atoi (d + 4)) * 86400;
}

// ---------------------------------------------------------------- UDP helpers (also used by the Mac test)
// one NTP exchange with ip:port; t1 / t4 on the wall clock
inline timecore::NtpResult queryNtp (const std::string& ip, int port, int timeoutMs)
{
    timecore::NtpResult r;
    const int fd = ::socket (AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) { r.why = "no socket"; return r; }
    sockaddr_in a {}; a.sin_family = AF_INET; a.sin_port = htons ((uint16_t) port);
    if (::inet_pton (AF_INET, ip.c_str(), &a.sin_addr) != 1) { ::close (fd); r.why = "bad address"; return r; }
    if (::connect (fd, (sockaddr*) &a, sizeof a) != 0) { ::close (fd); r.why = "no route"; return r; }
    for (int attempt = 0; attempt < 2 && ! r.ok; ++attempt)
    {
        uint8_t q[48], b[128];
        const double t1 = wallNow();
        timecore::ntpRequest (q, t1);
        if (::send (fd, q, sizeof q, 0) != (ssize_t) sizeof q) { r.why = "send failed"; continue; }
        pollfd p { fd, POLLIN, 0 };
        const double until = monoNow() + timeoutMs / 1000.0;
        while (true)
        {
            const int left = (int) ((until - monoNow()) * 1000.0);
            if (left <= 0 || ::poll (&p, 1, left) <= 0) { r.why = "no answer"; break; }
            const ssize_t n = ::recv (fd, b, sizeof b, 0);
            const double t4 = wallNow();
            if (n <= 0) { r.why = "no answer"; break; }
            r = timecore::ntpParse (b, (size_t) n, t1, t4);
            if (r.ok || r.why != "reply does not match the request") break;   // a late reply to the first try: read on
        }
    }
    ::close (fd);
    return r;
}
// "a.b.c.d" for host: the system resolver, else one A query to each DNS server given (stock: empty resolv.conf)
inline std::string resolve (const std::string& host, const std::vector<std::string>& dns, int dnsPort = 53, int timeoutMs = 2000)
{
    in_addr tmp {};
    if (::inet_pton (AF_INET, host.c_str(), &tmp) == 1) return host;
    addrinfo hints {}; hints.ai_family = AF_INET; hints.ai_socktype = SOCK_DGRAM;
    addrinfo* res = nullptr;
    if (dns.empty() && ::getaddrinfo (host.c_str(), "123", &hints, &res) == 0 && res != nullptr)
    {
        char s[INET_ADDRSTRLEN] {};
        ::inet_ntop (AF_INET, &((sockaddr_in*) res->ai_addr)->sin_addr, s, sizeof s);
        ::freeaddrinfo (res);
        return s;
    }
    for (auto& server : dns)
    {
        const int fd = ::socket (AF_INET, SOCK_DGRAM, 0);
        if (fd < 0) continue;
        sockaddr_in a {}; a.sin_family = AF_INET; a.sin_port = htons ((uint16_t) dnsPort);
        if (::inet_pton (AF_INET, server.c_str(), &a.sin_addr) != 1 || ::connect (fd, (sockaddr*) &a, sizeof a) != 0) { ::close (fd); continue; }
        const uint16_t id = (uint16_t) ((unsigned long long) (monoNow() * 1000.0) & 0xffff);
        const auto q = timecore::dnsQuery (id, host);
        std::string ip;
        if (! q.empty() && ::send (fd, q.data(), q.size(), 0) == (ssize_t) q.size())
        {
            pollfd p { fd, POLLIN, 0 };
            uint8_t b[512];
            if (::poll (&p, 1, timeoutMs) > 0) { const ssize_t n = ::recv (fd, b, sizeof b, 0); if (n > 0) ip = timecore::dnsFirstA (b, (size_t) n, id); }
        }
        ::close (fd);
        if (! ip.empty()) return ip;
    }
    return {};
}

// ---------------------------------------------------------------- the clock
class Clock
{
public:
    static Clock& get() { static Clock c; return c; }

    // ---- settings (UTILITY > SYSTEM > DATE / TIME); any thread
    void setZone (const std::string& id)
    {
        {
            const std::lock_guard<std::mutex> l (lock);
            zoneId = timecore::zones()[(size_t) timecore::zoneIndex (id)].id;
            tz = timecore::parseTz (timecore::zones()[(size_t) timecore::zoneIndex (id)].posix);
        }
        applyKernelTz();
    }
    void setMode (int m) { mode.store (juce::jlimit (0, 2, m)); wake(); }
    std::string zone() const { const std::lock_guard<std::mutex> l (lock); return zoneId; }

    // ---- state
    void assume (timecore::Trust t, const juce::String& src) { trustV.store ((int) t); const std::lock_guard<std::mutex> l (lock); source = src; }   // tests (uisweep)
    timecore::Trust trust() const { return (timecore::Trust) trustV.load(); }
    bool synced() const { return trust() == timecore::Trust::Synced; }
    i64 now() const { return (i64) std::floor (wallNow()); }
    timecore::Local local (i64 t) const { const std::lock_guard<std::mutex> l (lock); return timecore::toLocal (tz, t); }
    timecore::Local localNow() const { return local (now()); }
    juce::String lastSource() const { const std::lock_guard<std::mutex> l (lock); return source; }
    // UTILITY info row: "2026-12-19 14:32  NTP (ROUTER)" / "... ESTIMATED" / "NOT SET" (NTP = set from the network
    // in this power cycle; an app restart / warm restart keeps it through the clock / the RTC)
    juce::String statusText() const
    {
        if (trust() == timecore::Trust::Unknown) return "NOT SET";
        const auto l = localNow();
        juce::String s = juce::String (timecore::dateText (l)) + " " + timecore::hhmm (l) + "  ";
        if (synced())
        {
            const auto src = lastSource();
            return s + (src == "dhcp ntp server" ? "NTP (DHCP)" : src == "router" ? "NTP (ROUTER)" : src == "pool.ntp.org" ? "NTP (POOL)" : "NTP");
        }
        return s + "ESTIMATED";
    }

    // ---- recording stamps (BWF bext + RIFF INFO ICRD) for a recording that started at wall time `start`
    std::unordered_map<juce::String, juce::String> wavMeta (double start, double rate, const juce::String& what) const
    {
        std::unordered_map<juce::String, juce::String> m;
        if (start < (double) buildFloor() - 86400.0 * 365.0) return m;  // no believable time at all: no stamp
        const auto l = local ((i64) std::floor (start));
        const bool est = ! synced();
        // bext Description (max 256): what it is + the clock's state; Originator "EMBER16 SP-16"
        const juce::String desc = what + (est ? " (time estimated: no network time yet)" : juce::String());
        m[juce::WavAudioFormat::bwavDescription] = desc;
        m[juce::WavAudioFormat::bwavOriginator] = "EMBER16 SP-16";
        m[juce::WavAudioFormat::bwavOriginatorRef] = juce::String();
        m[juce::WavAudioFormat::bwavOriginationDate] = timecore::dateText (l);
        m[juce::WavAudioFormat::bwavOriginationTime] = timecore::timeText (l);
        m[juce::WavAudioFormat::bwavTimeReference] = juce::String (timecore::samplesSinceMidnight (l, rate));
        m[juce::WavAudioFormat::bwavCodingHistory] = juce::String();
        m[juce::WavAudioFormat::riffInfoDateCreated] = juce::String (timecore::dateText (l)) + " " + timecore::timeText (l);
        m[juce::WavAudioFormat::riffInfoSoftware] = "EMBER16";
        return m;
    }

    // a rewritten copy of a whole file (NORMALIZE) keeps its source's stamp: the bext + ICRD values only
    static std::unordered_map<juce::String, juce::String> carry (const juce::StringPairArray& in)
    {
        std::unordered_map<juce::String, juce::String> m;
        for (auto& k : in.getAllKeys())
            if (k.startsWith ("bwav ") || k == juce::WavAudioFormat::riffInfoDateCreated || k == juce::WavAudioFormat::riffInfoSoftware) m[k] = in[k];
        return m;
    }

    // ---- start (UI thread, initialise(), before the audio threads); onUnit false (Mac): read only, nothing set
    void startEarly (bool onUnit, const std::string& zoneIdIn, int modeIn)
    {
        unit = onUnit;
        mode.store (juce::jlimit (0, 2, modeIn));
        setZone (zoneIdIn);
        timecore::StartIn in;
        in.sys = now(); in.rtc = readRtc(); in.saved = readSaved(); in.floor = buildFloor();
        in.bootSynced = juce::File (kBootState).loadFileAsString().startsWith ("synced");
        const auto o = timecore::chooseStart (in);
        if (o.step && unit) setWall ((double) o.now);
        trustV.store ((int) o.trust);
        if (o.trust == timecore::Trust::Synced) { const std::lock_guard<std::mutex> l (lock); source = o.source; }
        applyKernelTz();
        const auto lt = localNow();
        logLine ("clock: start " + juce::String (timecore::dateText (lt)) + " " + timecore::timeText (lt) + " " + juce::String (zone())
                 + " (system " + juce::String (in.sys) + ", rtc " + juce::String (in.rtc) + ", saved " + juce::String (in.saved)
                 + ", build " + juce::String (in.floor) + "): " + (o.step ? "set from " : "kept, ") + o.source + ", "
                 + (o.trust == timecore::Trust::Synced ? "synced" : o.trust == timecore::Trust::Estimated ? "estimated until NTP answers" : "unknown")
                 + ", network time " + timecore::modeName (mode.load()));
    }
    void startWorker()
    {
        if (worker.joinable()) return;
        run.store (true);
        worker = std::thread ([this] { loop(); });
    }
    // clean exit: save the time, stop the worker (it may sit in a DHCP / NTP wait for a few seconds: detached then)
    void stop()
    {
        save();
        run.store (false); wake();
        if (worker.joinable())
        {
            for (int i = 0; i < 300 && ! stopped.load(); ++i) std::this_thread::sleep_for (std::chrono::milliseconds (10));
            if (stopped.load()) worker.join(); else worker.detach();
        }
    }
    void hold (bool h) { held.store (h); }                              // standby: no data-folder writes while it remounts
    void save()
    {
        if (held.load() || trust() == timecore::Trust::Unknown || now() < buildFloor()) return;
        const juce::File f (kSaved), tmp (juce::String (kSaved) + ".tmp");
        if (! tmp.replaceWithText (juce::String (now()) + "\n")) return;
        if (const int fd = ::open (tmp.getFullPathName().toRawUTF8(), O_RDONLY); fd >= 0) { ::fsync (fd); ::close (fd); }
        tmp.moveFileTo (f);
    }

private:
    static constexpr const char* kSaved = PLAT_DATA_DIR "/sp16app_time.txt";
    static constexpr const char* kBootState = "/tmp/sp16_time.state";       // RAM: this boot only
    static constexpr const char* kLease = "/tmp/sp16_lease";

    mutable std::mutex lock;
    std::string zoneId = "America/Chicago";
    timecore::Tz tz = timecore::parseTz ("CST6CDT,M3.2.0,M11.1.0");
    juce::String source;
    std::atomic<int> trustV { 0 }, mode { 0 }, kernelOff { 1 << 30 };
    std::atomic<bool> run { false }, stopped { false }, tzCalled { false }, held { false };
    bool unit = false;
    std::thread worker;
    std::mutex waitLock; std::condition_variable waitCv; bool woken = false;

    void wake() { { const std::lock_guard<std::mutex> l (waitLock); woken = true; } waitCv.notify_all(); }
    // sleep up to `secs` (a setting change or stop() wakes it)
    void nap (double secs)
    {
        std::unique_lock<std::mutex> l (waitLock);
        waitCv.wait_for (l, std::chrono::milliseconds ((long long) (secs * 1000.0)), [this] { return woken || ! run.load(); });
        woken = false;
    }

    i64 readSaved() const { const auto t = juce::File (kSaved).loadFileAsString().trim(); return t.containsOnly ("0123456789") && t.isNotEmpty() ? t.getLargeIntValue() : -1; }
    i64 readRtc() const
    {
       #ifdef __linux__
        if (! unit) return -1;
        const int fd = ::open ("/dev/rtc0", O_RDONLY);
        if (fd < 0) return -1;
        struct rtc_time r {};
        const int ok = ::ioctl (fd, RTC_RD_TIME, &r);
        ::close (fd);
        if (ok != 0) return -1;
        return timecore::daysFromCivil (r.tm_year + 1900, r.tm_mon + 1, r.tm_mday) * 86400 + r.tm_hour * 3600 + r.tm_min * 60 + r.tm_sec;
       #else
        return -1;
       #endif
    }
    bool writeRtc (i64 t) const
    {
       #ifdef __linux__
        const int fd = ::open ("/dev/rtc0", O_WRONLY);
        if (fd < 0) return false;
        int y, mo, d;
        timecore::civilFromDays (t / 86400, y, mo, d);
        struct rtc_time r {};
        r.tm_year = y - 1900; r.tm_mon = mo - 1; r.tm_mday = d;
        r.tm_hour = (int) (t % 86400 / 3600); r.tm_min = (int) (t % 3600 / 60); r.tm_sec = (int) (t % 60);
        const int ok = ::ioctl (fd, RTC_SET_TIME, &r);
        ::close (fd);
        return ok == 0;
       #else
        (void) t; return false;
       #endif
    }
    bool setWall (double t) const
    {
        struct timespec ts; ts.tv_sec = (time_t) std::floor (t); ts.tv_nsec = (long) ((t - std::floor (t)) * 1e9);
        return ::clock_settime (CLOCK_REALTIME, &ts) == 0;
    }
    static bool oldKernel()
    {
       #ifdef __linux__
        struct utsname u {}; return ::uname (&u) == 0 && u.release[0] == '3' && u.release[1] == '.';
       #else
        return false;
       #endif
    }
    // the kernel's time zone (vfat file times) = the zone's offset now; again when it changes (summer time)
    void applyKernelTz()
    {
        if (! unit) return;
        const int off = local (now()).offset;
        if (kernelOff.exchange (off) == off) return;
        struct timezone z {}; z.tz_minuteswest = -off / 60; z.tz_dsttime = 0;
        int r;
        const double before = wallNow();
       #ifdef __linux__
        if (! tzCalled.exchange (true))
        {   // the first call of a boot with tz and no time shifts the clock by the offset on BOTH kernels (3.0
            // warp_clock, 6.12 timekeeping_warp_clock: seen on 6.12, +6 h): pass the time with it. Raw call with the
            // kernel's own timeval (two longs on ARM): newer glibc refuses tv + tz together
            struct { long sec, usec; } ktv; struct timeval tv; ::gettimeofday (&tv, nullptr);
            ktv.sec = (long) tv.tv_sec; ktv.usec = (long) tv.tv_usec;
            r = (int) ::syscall (SYS_settimeofday, &ktv, &z);
        }
        else r = (int) ::syscall (SYS_settimeofday, nullptr, &z);   // tz only (glibc 2.13 marks tv nonnull)
       #else
        r = ::settimeofday (nullptr, &z);
       #endif
        if (const double jump = wallNow() - before; std::fabs (jump) > 1.0)
        {   // a warp anyway (another process made the boot's first tz call differently?): undo it
            setWall (wallNow() - jump);
            logLine ("clock: the kernel time zone call moved the clock " + juce::String (jump, 0) + " s: undone");
        }
        logLine ("clock: kernel time zone UTC" + juce::String (off >= 0 ? "+" : "") + juce::String (off / 3600.0, 2) + " (FAT file times)"
                 + (r == 0 ? juce::String() : " FAILED errno " + juce::String (errno)));
    }

    // ---------------------------------------------------------------- the worker
    static juce::String sh (const juce::String& s) { return "'" + s.replace ("'", "'\\''") + "'"; }
    // as sys::runShell (System.h), here so the Mac test needs no System.h; vforked from this thread (the app locks its memory: no fork copy), so the child
    // inherits its nice 19 / core 0
    static int shell (const juce::String& cmd)
    {
        const pid_t pid = ::vfork();
        if (pid == 0) { ::execl ("/bin/sh", "sh", "-c", cmd.toRawUTF8(), (char*) nullptr); ::_exit (127); }
        if (pid < 0) return -1;
        int st = 0;
        while (::waitpid (pid, &st, 0) < 0) if (errno != EINTR) { st = -1; break; }
        return st;
    }
    static std::string readText (const char* p) { return juce::File (p).loadFileAsString().toStdString(); }
    static std::string eth0Address()
    {
       #ifdef __linux__
        ifaddrs* l = nullptr; std::string a;
        if (::getifaddrs (&l) != 0) return a;
        for (auto* i = l; i != nullptr; i = i->ifa_next)
            if (i->ifa_addr != nullptr && i->ifa_addr->sa_family == AF_INET && std::strcmp (i->ifa_name, "eth0") == 0)
            { char s[INET_ADDRSTRLEN] {}; ::inet_ntop (AF_INET, &((sockaddr_in*) i->ifa_addr)->sin_addr, s, sizeof s); a = s; break; }
        ::freeifaddrs (l);
        return a;
       #else
        return {};
       #endif
    }
    static bool carrier() { return juce::File ("/sys/class/net/eth0/carrier").loadFileAsString().trim() == "1"; }
    static bool netwatchRunning()
    {
        const int pid = juce::File ("/tmp/sp16_netwatch.pid").loadFileAsString().trim().getIntValue();
        return pid > 1 && ::kill (pid, 0) == 0;
    }
    // one DHCP exchange; its script writes the lease (and configures eth0 when `configure`); a few seconds at most
    static void dhcp (bool configure)
    {
        if (auto* f = std::fopen ("/tmp/sp16_time_udhcpc.sh", "w"))
        {
            std::fputs ("#!/bin/sh\n"
                        "# [clock] EMBER16 network time: keeps the lease (NTP servers, router, DNS); configures eth0 only when asked\n"
                        "case \"$1\" in bound|renew)\n"
                        "  [ \"$SP16_CFG\" = 1 ] && /sbin/ifconfig $interface $ip netmask ${subnet:-255.255.255.0}\n"
                        "  printf 'ip=%s\\nrouter=%s\\nntpsrv=%s\\ndns=%s\\n' \"$ip\" \"$router\" \"$ntpsrv\" \"$dns\" > /tmp/sp16_lease.tmp && mv /tmp/sp16_lease.tmp /tmp/sp16_lease ;;\n"
                        "esac\nexit 0\n", f);
            std::fclose (f);
        }
        shell (juce::String ("( chmod +x /tmp/sp16_time_udhcpc.sh; PATH=/sbin:/usr/sbin:/bin:/usr/bin:$PATH SP16_CFG=") + (configure ? "1" : "0")
                       + " udhcpc -i eth0 -n -q -t 3 -T 2 -O ntpsrv -s /tmp/sp16_time_udhcpc.sh ) </dev/null >/dev/null 2>&1");
    }
    void pinLow()
    {
       #ifdef __linux__
        ::setpriority (PRIO_PROCESS, (id_t) ::syscall (SYS_gettid), 19);     // this thread only (Linux nice is per thread)
        sched_param sp {}; ::pthread_setschedparam (::pthread_self(), SCHED_OTHER, &sp);   // never an inherited RT policy
        cpu_set_t c; CPU_ZERO (&c); CPU_SET (0, &c);
        ::sched_setaffinity (0, sizeof c, &c);                             // core 0 (UI), never the audio cores
       #endif
    }

    bool syncOnce (juce::String& log)
    {
        const auto m = (timecore::Mode) mode.load();
        if (! juce::File (kLease).existsAsFile()) dhcp (false);           // learn the lease's NTP servers / router / DNS
        const auto lease = timecore::parseLease (readText (kLease));
        const auto gw = timecore::defaultGateway (readText ("/proc/net/route"));
        const auto list = timecore::candidates (lease, gw, m);
        if (list.empty()) { log = "no NTP server known (no router in the lease, no default route)"; return false; }
        const std::string router = ! lease.router.empty() ? lease.router[0] : gw;
        for (auto& c : list)
        {
            if (! run.load() || (int) m != mode.load()) return false;
            std::string ip = c.host;
            if (c.source == "pool.ntp.org")
            {
                ip = resolve (c.host, gw.empty() ? lease.dns : std::vector<std::string>());   // stock: no resolv.conf
                if (ip.empty()) { log << "pool.ntp.org: no DNS answer; "; continue; }
            }
            // stock has no default route: one host route via the router for this exchange (never the default route)
            const bool hostRoute = gw.empty() && ! router.empty() && ip != router && c.source == "pool.ntp.org";
            if (hostRoute) shell ("PATH=/sbin:/usr/sbin:/bin:/usr/bin:$PATH; route add -host " + sh (ip) + " gw " + sh (router) + " 2>/dev/null || ip route add " + sh (ip) + " via " + sh (router) + " 2>/dev/null");
            const auto r = queryNtp (ip, 123, 2000);
            if (hostRoute) shell ("PATH=/sbin:/usr/sbin:/bin:/usr/bin:$PATH; route del -host " + sh (ip) + " gw " + sh (router) + " 2>/dev/null || ip route del " + sh (ip) + " 2>/dev/null");
            if (! r.ok) { log << juce::String (c.source) << " " << juce::String (ip) << ": " << juce::String (r.why) << "; "; continue; }
            const double target = wallNow() + r.offset;
            if (! timecore::plausible ((i64) target, buildFloor())) { log << juce::String (c.source) << " " << juce::String (ip) << ": implausible time " << juce::String ((i64) target) << "; "; continue; }
            // forward: step. Backward: slew (adjtime) up to 10 s; a backward STEP would stall every timed wait that
            // runs on the wall clock (glibc 2.13: condition variables, JUCE timers) by the step. Our start time is never
            // ahead of the real time (saved / build date / an RTC set from NTP), so big backward offsets do not happen.
            const bool step = r.offset > 0.1 || r.offset < -10.0;
            const bool slew = ! step && r.offset < -0.1;
            if (step && ! setWall (target)) { log << "cannot set the clock (errno " << errno << "); "; return false; }
            if (slew) { struct timeval d; d.tv_sec = (time_t) std::floor (r.offset); d.tv_usec = (suseconds_t) ((r.offset - std::floor (r.offset)) * 1e6); ::adjtime (&d, nullptr); }
            const bool rtc = writeRtc (now());
            { const std::lock_guard<std::mutex> l (lock); source = juce::String (c.source); }
            trustV.store ((int) timecore::Trust::Synced);
            juce::File (kBootState).replaceWithText ("synced " + juce::String (now()) + " " + juce::String (c.source) + " " + juce::String (ip) + "\n");
            applyKernelTz();
            save();
            const auto lt = localNow();
            log = log + juce::String ("synced from ") + juce::String (c.source) + " " + juce::String (ip) + " (stratum " + juce::String (r.stratum) + ", delay "
                + juce::String (r.delay * 1000.0, 1) + " ms): " + (step ? "clock stepped " + juce::String (r.offset, 3) + " s" : slew ? "clock slewed " + juce::String (r.offset, 3) + " s" : "clock within 0.1 s")
                + ", now " + timecore::dateText (lt) + " " + timecore::timeText (lt) + (rtc ? ", RTC written" : ", RTC NOT written");
            return true;
        }
        return false;
    }

    void loop()
    {
        pinLow();
        double nextSave = monoNow() + 600.0, nextSync = monoNow() + 2.0, backoff = 30.0;
        bool wasNet = false, triedCfg = false;
        while (run.load())
        {
            nap (5.0);
            if (! run.load()) break;
            applyKernelTz();                                               // summer time start / end
            const double t = monoNow();
            if (t >= nextSave) { save(); nextSave = t + 600.0; }
            if (! unit || mode.load() == (int) timecore::Mode::Off) continue;
            const bool c = carrier();
            auto a = eth0Address();
            if (c && (a.empty() || a == "192.168.1.103") && ! triedCfg && ! netwatchRunning() && oldKernel())
            {   // stock with no network brought up (no watcher, NETWORK AUDIO off): ask DHCP once, as NETWORK AUDIO does
                triedCfg = true;
                logLine ("clock: eth0 " + juce::String (a.empty() ? "has no address" : a) + ": asking the network's DHCP");
                dhcp (true);
                a = eth0Address();
            }
            const bool net = c && ! a.empty();
            if (net && ! wasNet) { nextSync = juce::jmin (nextSync, t + 1.0); backoff = 30.0; }   // the cable (back) in
            if (! c) triedCfg = false;
            wasNet = net;
            if (! net || t < nextSync) continue;
            juce::String log;
            const bool ok = syncOnce (log);
            logLine ("clock: network time " + juce::String (timecore::modeName (mode.load())) + ": " + (ok ? log : "failed: " + log));
            if (ok) { nextSync = t + 6 * 3600.0; backoff = 30.0; }
            else
            {
                nextSync = t + backoff; backoff = juce::jmin (backoff * 2.0, 1800.0);
                juce::File (kLease).deleteFile();                          // ask DHCP again next time (another network?)
            }
        }
        stopped.store (true);
    }
};
} // namespace nettime
