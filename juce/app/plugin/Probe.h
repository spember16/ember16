// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [plugintrack] Crash-safe scan of a .clap file: a child process (our own executable with --clap-probe <path>) opens it,
// lists its plug-ins and tries each (create, init, activate, 64 blocks of 64 frames with a note, destroy), printing as
// it goes, so a plug-in that crashes or hangs takes down only the child. The parent (vfork + exec: no copy-on-write
// of the app's memory while the audio thread runs) reads the lines with a time limit.
//   child stdout:  DESC <tab> id <tab> name <tab> vendor <tab> version <tab> I|E|- <tab> features
//                  TRY <tab> id                         (before it is made)
//                  OK <tab> id <tab> create ms <tab> avg us per 64-frame block <tab> summary
//                  FAIL <tab> id <tab> why
//                  PROBE ok | PROBE fail <why>
// A TRY without its OK / FAIL = that plug-in crashed or hung the probe.
#pragma once
#include "ClapHost.h"
#include <csignal>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>
#include <cerrno>

namespace plug
{
struct ProbeResult
{
    struct Item { Desc d; bool ok = false; std::string why, summary; double createMs = 0.0, blockUs = 0.0; };
    std::vector<Item> items;
    bool finished = false;          // the child printed PROBE ok / fail and exited
    std::string error, raw;
    double ms = 0.0;
    const Item* find (const std::string& id) const { for (auto& i : items) if (i.d.id == id) return &i; return nullptr; }
};

// child side (main of our executable): returns the exit code
inline int probeChild (const char* path)
{
    std::setvbuf (stdout, nullptr, _IOLBF, 0);
    mainThread() = pthread_self();
    logHook() = [] (const char*) {};                       // the parent's log only gets our lines
    auto& L = openLibrary (path);
    if (! L.ok()) { std::printf ("PROBE fail %s\n", L.error.c_str()); return 2; }
    for (auto& d : L.descs)
        std::printf ("DESC\t%s\t%s\t%s\t%s\t%s\t%s\n", d.id.c_str(), d.name.c_str(), d.vendor.c_str(), d.version.c_str(),
                     d.instrument ? "I" : d.effect ? "E" : "-", d.features.c_str());
    for (auto& d : L.descs)
    {
        std::printf ("TRY\t%s\n", d.id.c_str());
        std::fflush (stdout);
        std::string err;
        const uint64_t t0 = nowNs();
        auto in = Instance::create (L, d.id, 44100.0, err);
        const double cms = (double) (nowNs() - t0) / 1e6;
        if (! in) { std::printf ("FAIL\t%s\t%s\n", d.id.c_str(), err.c_str()); continue; }
        float l[64], r[64], il[64] {}, ir[64] {};
        for (int i = 0; i < 64; ++i) il[i] = ir[i] = (float) std::sin (i * 0.1) * 0.25f;
        clap_event_transport_t tr {};
        tr.header.size = sizeof tr; tr.header.type = CLAP_EVENT_TRANSPORT;
        tr.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_HAS_BEATS_TIMELINE | CLAP_TRANSPORT_HAS_TIME_SIGNATURE;
        tr.tempo = 120.0; tr.tsig_num = 4; tr.tsig_denom = 4;
        uint64_t ns = 0;
        for (int b = 0; b < 64; ++b)
        {
            if (b == 2) in->noteOn (60, 0.8, 64 * 40);
            const uint64_t a = nowNs();
            in->process (l, r, 64, &tr, il, ir);
            ns += nowNs() - a;
            in->endBlock();
        }
        in->idle();
        std::printf ("OK\t%s\t%.1f\t%.1f\t%s\n", d.id.c_str(), cms, (double) ns / 64.0 / 1000.0, in->summary().c_str());
        std::fflush (stdout);
    }
    std::printf ("PROBE ok\n");
    std::fflush (stdout);
    closeLibraries();                                       // [sp16conf] SPEC 10.1: init / deinit pairs in the probe too
    return 0;
}

inline std::vector<std::string> splitTabs (const std::string& s)
{
    std::vector<std::string> v; size_t a = 0;
    for (;;) { const size_t b = s.find ('\t', a); v.push_back (s.substr (a, b == std::string::npos ? std::string::npos : b - a)); if (b == std::string::npos) break; a = b + 1; }
    return v;
}

// parent side: runs `exe --clap-probe path`, at most timeoutMs. Any thread (no app state touched).
// our own executable's real path (the parent resolves /proc/self/exe once: an exec of the link itself fails under the
// emulator's user-mode CPU)
inline std::string selfExe()
{
#ifdef __linux__
    char b[1024]; const ssize_t n = readlink ("/proc/self/exe", b, sizeof b - 1);
    if (n > 0) { b[n] = 0; return b; }
#endif
    return "/proc/self/exe";
}
inline ProbeResult probe (const std::string& exe, const std::string& path, int timeoutMs = 30000)
{
    ProbeResult res;
    const uint64_t t0 = nowNs();
    int pfd[2];
    if (pipe (pfd) != 0) { res.error = "pipe failed"; return res; }
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    const pid_t pid = vfork();
#pragma GCC diagnostic pop
    if (pid == 0)
    {
        dup2 (pfd[1], 1); close (pfd[0]); close (pfd[1]);
        execl (exe.c_str(), "sp16app-clap-probe", "--clap-probe", path.c_str(), (char*) nullptr);
        char b[96]; const int n = std::snprintf (b, sizeof b, "PROBE fail exec errno %d\n", errno);
        if (n > 0) { ssize_t w = write (1, b, (size_t) n); (void) w; }
        _exit (127);
    }
    close (pfd[1]);
    if (pid < 0) { close (pfd[0]); res.error = "fork failed"; return res; }
    int status = 0; bool done = false;
    for (;;)
    {
        pollfd p { pfd[0], POLLIN, 0 };
        if (poll (&p, 1, 50) > 0)
        {
            char b[1024];
            const ssize_t n = read (pfd[0], b, sizeof b);
            if (n > 0) res.raw.append (b, (size_t) n);
        }
        if (waitpid (pid, &status, WNOHANG) == pid) { done = true; break; }
        if ((int) ((nowNs() - t0) / 1000000ull) > timeoutMs) break;
    }
    if (! done) { kill (pid, SIGKILL); waitpid (pid, &status, 0); }
    for (;;) { char b[1024]; pollfd p { pfd[0], POLLIN, 0 }; if (poll (&p, 1, 0) <= 0) break; const ssize_t n = read (pfd[0], b, sizeof b); if (n <= 0) break; res.raw.append (b, (size_t) n); }
    close (pfd[0]);
    res.ms = (double) (nowNs() - t0) / 1e6;
    std::string tried;
    size_t a = 0;
    while (a < res.raw.size())
    {
        size_t e = res.raw.find ('\n', a); if (e == std::string::npos) e = res.raw.size();
        const auto f = splitTabs (res.raw.substr (a, e - a));
        a = e + 1;
        if (f[0] == "DESC" && f.size() >= 7)
        {
            ProbeResult::Item it; it.d.id = f[1]; it.d.name = f[2]; it.d.vendor = f[3]; it.d.version = f[4];
            it.d.instrument = f[5] == "I"; it.d.effect = f[5] == "E"; it.d.features = f[6]; it.why = "not tried";
            res.items.push_back (it);
        }
        else if (f[0] == "TRY" && f.size() >= 2) tried = f[1];
        else if ((f[0] == "OK" || f[0] == "FAIL") && f.size() >= 3)
        {
            for (auto& it : res.items)
                if (it.d.id == f[1])
                {
                    it.ok = f[0] == "OK"; it.why = it.ok ? "" : f[2];
                    if (it.ok && f.size() >= 5) { it.createMs = std::atof (f[2].c_str()); it.blockUs = std::atof (f[3].c_str()); it.summary = f[4]; }
                }
            tried.clear();
        }
        else if (f[0].rfind ("PROBE ok", 0) == 0) res.finished = true;
        else if (f[0].rfind ("PROBE fail", 0) == 0) { res.finished = true; res.error = f[0].substr (11); }
    }
    if (! tried.empty())
        for (auto& it : res.items) if (it.d.id == tried) it.why = done ? (WIFSIGNALED (status) ? "crashed (signal " + std::to_string (WTERMSIG (status)) + ")" : "probe exited") : "hung (killed)";
    if (! res.finished && res.error.empty())
        res.error = ! done ? "probe hung (killed after " + std::to_string (timeoutMs / 1000) + " s)"
                  : WIFSIGNALED (status) ? "probe crashed (signal " + std::to_string (WTERMSIG (status)) + ")" : "probe exit " + std::to_string (WEXITSTATUS (status));
    return res;
}
}
