// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [keylearn] the app's side of KeyLearn.h: asks a child process (this program with --key-learn, lowest priority) to listen to a plug-in,
// one at a time, and keeps what it heard in <data>/sp16app_pluginkeys.txt: a file that changed, or other switches, is listened to again.
#pragma once
#include <JuceHeader.h>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include "KeyLearn.h"
#include "Probe.h"
#include "../Log.h"

class KeyEar
{
public:
    static KeyEar& get() { static KeyEar e; return e; }
    void configure (const juce::String& exe_, const juce::String& dataDir)      // empty exe = off (tests): names decide (GlobalKeyPlug detect)
    {
        const std::lock_guard<std::mutex> l (m); exe = exe_.toStdString(); file = dataDir.isEmpty() ? juce::File() : juce::File (dataDir + "/sp16app_pluginkeys.txt"); known.clear();
        juce::StringArray lines; if (file != juce::File()) lines.addLines (file.loadFileAsString());
        for (auto& q : lines) { const auto f = plug::splitTabs (q.toStdString()); keylearn::Result r; if (f.size() > 4 && f[0] == "K2" && keylearn::parse (f, 5, r)) known[f[1] + "\t" + f[2] + "\t" + f[3] + "\t" + f[4]] = r; }
    }
    bool on() { const std::lock_guard<std::mutex> l (m); return ! exe.empty(); }
    enum Answer { Heard, Listening, Failed };
    // UI thread: what is known about this plug-in with these switches; not known = it is asked now
    Answer ask (const std::string& path, const std::string& id, const std::string& sw, keylearn::Result& out)
    {
        const auto k = stamp (path) + "\t" + id + "\t" + sw; const std::lock_guard<std::mutex> l (m);
        if (auto it = known.find (k); it != known.end()) { out = it->second; return Heard; }
        if (failed.count (k) != 0) return Failed;
        for (auto it = jobs.begin(); it != jobs.end();) if (it->path == path && it->id == id && it->key != k) { waiting.erase (it->key); it = jobs.erase (it); } else ++it;   // [keyfix] an older question about it: nobody waits for that any more (a track that does asks again)
        if (waiting.insert (k).second) { jobs.push_back ({ k, path, id, sw }); if (! th.joinable()) th = std::thread ([this] { run(); }); cv.notify_one(); }
        return Listening;
    }
    ~KeyEar() { { const std::lock_guard<std::mutex> l (m); stop = true; } cv.notify_one(); if (th.joinable()) th.join(); }
    // one listening, any thread; false = the child died / said nothing
    static bool listen (const std::string& exe, const std::string& path, const std::string& id, const std::string& sw, keylearn::Result& r, std::string& why, const std::atomic<bool>* quit = nullptr, int timeoutMs = 180000)
    {
        int pfd[2]; if (pipe (pfd) != 0) { why = "pipe"; return false; }
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
        const pid_t pid = vfork();
#pragma GCC diagnostic pop
        if (pid == 0) { dup2 (pfd[1], 1); close (pfd[0]); close (pfd[1]); execl (exe.c_str(), "sp16app-key-learn", "--key-learn", path.c_str(), id.c_str(), sw.c_str(), (char*) nullptr); _exit (127); }
        close (pfd[1]); if (pid < 0) { close (pfd[0]); why = "fork"; return false; }
        std::string raw; int status = 0; bool done = false; const uint64_t t0 = plug::nowNs();
        while (! done && (plug::nowNs() - t0) / 1000000ull < (uint64_t) timeoutMs && (quit == nullptr || ! quit->load()))
        {
            pollfd p { pfd[0], POLLIN, 0 }; if (poll (&p, 1, 100) > 0) { char b[1024]; const ssize_t n = read (pfd[0], b, sizeof b); if (n > 0) raw.append (b, (size_t) n); else if (n == 0) usleep (20000); }
            done = waitpid (pid, &status, WNOHANG) == pid;
        }
        if (! done) { kill (pid, SIGKILL); waitpid (pid, &status, 0); why = "took too long"; }
        for (;;) { char b[1024]; pollfd p { pfd[0], POLLIN, 0 }; if (poll (&p, 1, 0) <= 0) break; const ssize_t n = read (pfd[0], b, sizeof b); if (n <= 0) break; raw.append (b, (size_t) n); }
        close (pfd[0]);
        const auto at = raw.find ("KEY\t"); if (at == std::string::npos) { if (why.empty()) why = "ended with " + std::to_string (status); return false; }
        return keylearn::parse (plug::splitTabs (raw.substr (at, raw.find ('\n', at) - at)), 2, r);
    }
private:
    struct Job { std::string key, path, id, sw; };
    std::mutex m; std::condition_variable cv; std::thread th; std::atomic<bool> stop { false };
    std::string exe; juce::File file; std::map<std::string, keylearn::Result> known; std::set<std::string> failed, waiting; std::deque<Job> jobs;
    static std::string stamp (const std::string& path) { const juce::File f { juce::String (path) }; return std::to_string ((long long) f.getSize()) + "\t" + std::to_string ((long long) f.getLastModificationTime().toMilliseconds()); }
    void run()
    {
        for (;;)
        {
            Job j; std::string x; { std::unique_lock<std::mutex> l (m); cv.wait (l, [this] { return stop.load() || ! jobs.empty(); }); if (stop) return; j = jobs.front(); jobs.pop_front(); x = exe; }
            keylearn::Result r; std::string why; const uint64_t t0 = plug::nowNs(); const bool ok = listen (x, j.path, j.id, j.sw, r, why, &stop); if (stop) return;
            logLine ("key: listened to " + juce::String (j.id) + " (" + juce::String ((juce::int64) ((plug::nowNs() - t0) / 1000000ull)) + " ms): " + (ok ? juce::String (r.kind == keylearn::Knob ? "KNOB: " : r.kind == keylearn::Notes ? "NOTES: " : "NONE: ") + juce::String (r.why) : "FAILED: " + juce::String (why)));
            const std::lock_guard<std::mutex> l (m); waiting.erase (j.key); if (! ok) { failed.insert (j.key); continue; }
            known[j.key] = r;
            if (file != juce::File())
            {
                juce::String t; char b[64]; for (auto& [k, q] : known) { t << "K2\t" << juce::String (k) << "\t" << q.kind << "\t" << (q.own ? 1 : 0) << "\t" << juce::String ((juce::int64) q.id) << "\t"; for (int i = 0; i < 12; ++i) { std::snprintf (b, sizeof b, "%s%g", i ? "," : "", q.val[i]); t << b; } t << "\t" << q.scaleId << "\t" << q.major << "\t" << q.minor << "\t" << juce::String (q.why) << "\n"; }
                const auto tmp = file.getSiblingFile (file.getFileName() + ".part"); if (tmp.replaceWithText (t, false, false, "\n")) tmp.moveFileTo (file);
            }
        }
    }
};
