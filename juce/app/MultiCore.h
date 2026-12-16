// [multicore] Multi-core audio (OPTIMIZATION_NOTES.md item 20). The audio thread (core 1) and up to two helper threads
// (roles audio_help1 / audio_help2: FIFO 79 on cores 2 and 3, src/threads.h) render the 16 tracks of each mix piece
// (Engine::mixPiece) between them; everything that crosses tracks (bus / send sums in track order 0..15, MIXER meters,
// RENDER AUDIO stems, the master) stays on the audio thread after the join, so the output is bit-identical to one core.
//
// Per piece (no locks, no allocation, no logging; syscalls only to wake a sleeping thread):
//   1. assign: every track gets an owner core, greedy by last measured cost (largest first, to the least loaded core;
//      a track keeps its previous core unless that costs more than kStickUs of imbalance: its caches stay warm). A
//      piece whose predicted total is small runs inline on the audio thread (no hand-off cost at idle).
//   2. publish: tk[t] = gen * 4 + owner, then gen (release); a helper parked in the futex is woken (bell). The audio
//      thread rings the bell at the top of each block already (beginBlock) so the wake-up overlaps the prep / seq work.
//   3. claim: a thread renders track t only after CAS tk[t]: gen * 4 + owner -> gen * 4 + 3, so a track is rendered
//      exactly once whoever gets it. The audio thread renders its own tracks, then waits for `remaining`; it STEALS
//      (claims and renders itself) the tracks of a helper that has not started this piece within wakeUs, and every
//      unclaimed track once the block passes stealPct of its budget. A track a helper already claimed cannot be taken
//      back: the audio thread then waits for it (spin, then futex with a 100 us timeout) and counts a late wait.
//   4. helpers spin spinUs after each piece (the block's next piece comes soon), then sleep in the futex until the next
//      block's bell (so the spin watchdog, threads_watchdog, sees them block every period).
// Engine default = 1 core, no threads (Mac tests make many Engines); Main.cpp starts the helpers (setting audioCores).
#pragma once
#include <algorithm>
#include <atomic>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <pthread.h>
#include <sched.h>
#include <time.h>
#ifdef __linux__
#include <linux/futex.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif
#include "../../src/threads.h"

extern "C" {
// src/audio.c: one call per block with the multi-core figures (weak no-op for Mac tests without audio.c)
void audio_mc_block (int cores, double main_us, const double* help_us, int helpers, int steals, int late, double wake_us, int forked, long help_faults,
                     int offloaded, int wakes, int arms, int disarms);
__attribute__((weak)) void audio_mc_block (int, double, const double*, int, int, int, double, int, long, int, int, int, int) {}
}

namespace mc
{
constexpr int kTracks = 16, kMaxCores = 3;

inline double now() { timespec t; clock_gettime (CLOCK_MONOTONIC, &t); return (double) t.tv_sec + (double) t.tv_nsec * 1e-9; }
inline void relax()
{
#if defined(__arm__) || defined(__aarch64__)
    __asm__ volatile ("yield" ::: "memory");
#elif defined(__x86_64__) || defined(__i386__)
    __asm__ volatile ("pause" ::: "memory");
#endif
}
// futex on a 32-bit atomic; timeoutNs 0 = no timeout. Other systems (Mac tests): a short sleep (correct, slower).
inline void futexWait (std::atomic<uint32_t>& w, uint32_t v, long timeoutNs)
{
#ifdef __linux__
    timespec ts { 0, timeoutNs }, * tp = timeoutNs > 0 ? &ts : nullptr;
    syscall (SYS_futex, reinterpret_cast<uint32_t*> (&w), FUTEX_WAIT_PRIVATE, v, tp, nullptr, 0);
#else
    timespec ts { 0, timeoutNs > 0 && timeoutNs < 50000 ? timeoutNs : 50000 };
    if (w.load() == v) nanosleep (&ts, nullptr);
#endif
}
inline void futexWake (std::atomic<uint32_t>& w)
{
#ifdef __linux__
    syscall (SYS_futex, reinterpret_cast<uint32_t*> (&w), FUTEX_WAKE_PRIVATE, INT_MAX, nullptr, nullptr, 0);
#else
    (void) w;
#endif
}
// flush denormals to zero, as the audio thread does (audio.c set_ftz): the same FPSCR on every core = the same output
inline void setFtz()
{
#if defined(__arm__) && (!defined(__SOFTFP__) || defined(__ARM_NEON__))
    unsigned x;
    __asm__ volatile ("vmrs %0, fpscr" : "=r" (x));
    x |= 1u << 24;
    __asm__ volatile ("vmsr fpscr, %0" : : "r" (x));
#endif
}
inline int ftzOn()                                  // 1 = FZ set, 0 = not, -1 = not an ARMv7 VFP build
{
#if defined(__arm__) && (!defined(__SOFTFP__) || defined(__ARM_NEON__))
    unsigned x;
    __asm__ volatile ("vmrs %0, fpscr" : "=r" (x));
    return (int) (x >> 24 & 1u);
#else
    return -1;
#endif
}

struct Config
{
    int spinUs = 0;          // helper: spin this long after a piece / a bell before parking in the futex ([opt] was 150:
                             // the unit's ALL CORES idled at ~13 % of a core per helper spinning; a second piece in a block
                             // is rare (a step inside the block) and its bell wakes a parked helper in ~2 us; tune spin:N)
    int wakeUs = 300;        // audio thread: steal a helper's tracks when it has not started the piece by then
    int stealPct = 60;       // audio thread: steal every unclaimed track once the block is past this % of its budget
    int minParUs = 40;       // predicted piece cost (us per 64 frames) below which the piece runs inline
    bool force = false;      // allow helpers on the audio thread's core (emulator function tests only: slow)
    bool spread = false;     // tests: track t on core t % cores whatever the costs (every core gets work)
    // [overflow] OVERFLOW mode (the default; false = "balance", even split): the audio thread keeps every track that
    // fits in keepPct % of the block budget (by last measured cost, its own tracks first: stickiness); only the rest go
    // to the helpers, the helper on core 3 first (core 2 also runs the FIFO 80 capture thread). A block whose predicted
    // total fits wakes no helper at all, and the helpers never spin (futex park right after their piece): with nothing
    // to offload cores 2-3 stay free for capture / panel / MIDI / strip.
    bool overflow = true;
    int keepPct = 55;
    float keepUs = -1.0f;    // tests: the target in us per 64 frames directly (-1 = keepPct of the budget)
    // [overflow] HYSTERESIS: after a block overflowed, the preferred helper stays ARMED (woken at each block start,
    // parks right after its piece, no spin) until holdMs after the last overflow - a heavy passage pays no wake-up
    // latency per block; then it is disarmed (woken only by a publish again)
    int holdMs = 3000;
};

class Pool
{
public:
    using Fn = void (*) (void* ctx, int track);
    Pool() = default;
    Pool (const Pool&) = delete;
    Pool& operator= (const Pool&) = delete;
    ~Pool() { stop(); }

    // the work function (the owner's constructor): also the 1-core path runs through it
    void bind (Fn f, void* c) { fn = f; ctx = c; }
    // UI thread, while the audio renderer is NOT running Engine::render. cores 1..3; returns the cores in use (1 =
    // helpers refused / not started; `why` says so). Logs one line.
    // [overflowfix] LIVE: safe while Engine::render runs. The audio thread adopts `want` at each block start; quiesce()
    // drops it to 1 core and waits until a block started on 1 core (or nothing renders), so helpers are stopped and
    // made while the audio thread neither reads the config nor hands out work, then `want` goes up again.
    int start (int cores, const Config& cfg, char* why, int whyLen)
    {
        stop();
        conf = cfg;
        if (why && whyLen > 0) why[0] = 0;
        cores = cores < 1 ? 1 : cores > kMaxCores ? kMaxCores : cores;
        if (cores == 1) return 1;
        calibrate();
        stopping.store (false);
        nh = 0;
        for (int w = 1; w < cores; ++w)
        {
            auto& h = hs[w];
            h.ready.store (0); h.mask = 0; h.ftz = -1; h.self = this; h.w = w;
            h.roleNo = conf.overflow && cores == 2 ? 2 : w;      // [overflow] one helper: the core 3 one (audio_help2)
            pthread_attr_t at; pthread_attr_init (&at);
            pthread_attr_setstacksize (&at, 256 * 1024);
            const int e = pthread_create (&h.th, &at, &Pool::helperMain, &h);
            pthread_attr_destroy (&at);
            if (e != 0) { if (why) std::snprintf (why, (size_t) whyLen, "helper %d not created (%s)", w, std::strerror (e)); break; }
            h.started = true; ++nh;
        }
        const double t0 = now();                               // helpers take their roles, then say ready (bounded)
        for (int w = 1; w <= nh; ++w) while (hs[w].ready.load() == 0 && now() - t0 < 1.0) { timespec ts { 0, 1000000 }; nanosleep (&ts, nullptr); }
        // the helpers must not share a core with the audio thread (a FIFO 80 spinner would starve them) or each other
        unsigned audioMask = threads_role_mask ("audio"), seenMask = audioMask;
        int ok = 0;
        for (int w = 1; w <= nh; ++w)
        {
            const unsigned m = hs[w].mask;
            if (hs[w].ready.load() == 0) { if (why && ! why[0]) std::snprintf (why, (size_t) whyLen, "helper %d did not start", w); break; }
            if (! conf.force && m != 0 && (m & seenMask) != 0)
            {
                if (why && ! why[0]) std::snprintf (why, (size_t) whyLen, "helper %d cores 0x%x overlap the audio thread / another helper (0x%x)", w, m, seenMask);
                break;
            }
            seenMask |= m;
            ++ok;
        }
        if (ok < nh) { const int keep = ok; stopFrom (keep + 1); nh = keep; }
        for (auto& c2 : cost) c2 = 0.0f;
        for (auto& o : owner) o = 0;
        armed = false; lastOvf = -1e9;                          // [overflow]
        want.store (1 + nh, std::memory_order_release);         // [overflowfix] the audio thread adopts it next block
        return 1 + nh;
    }
    void stop() { quiesce(); stopFrom (1); nh = 0; }
    int cores() const { return want.load(); }
    int helperFtz (int w) const { return w >= 1 && w <= nh ? hs[w].ftz : -1; }
    unsigned helperMask (int w) const { return w >= 1 && w <= nh ? hs[w].mask : 0u; }
    int helperRole (int w) const { return w >= 1 && w <= nh ? hs[w].roleNo : 0; }   // [overflow] audio_help<n>
    double spinCalNsPerIter() const { return nsPerIter; }
    double clockNs() const { return clockCostNs; }
    const Config& config() const { return conf; }

    // ---- audio thread --------------------------------------------------------------------------------------------
    // top of Engine::render: the block's start, its steal deadline, and the early bell (helpers wake during prep / seq)
    void beginBlock (double budgetS)
    {
        if (const int a = want.load (std::memory_order_acquire); a != active) { active = a; adopted.store (a, std::memory_order_release); }   // [overflowfix]
        blocksBegun.fetch_add (1, std::memory_order_release);
        if (active < 2) return;
        t0 = now();
        deadline = t0 + budgetS * conf.stealPct / 100.0;
        sampleBlock = (++blockNo & 3u) == 0;                    // per-track costs measured in 1 of 4 blocks
        mainUs = 0.0; steals = 0; lates = 0; wakeMax = 0.0; forked = 0; offloaded = 0; wakes = 0;
        budgetUs = budgetS * 1e6;
        if (conf.overflow)
        {   // [overflow] hysteresis: the armed helper is woken early; disarmed once holdMs passed without an overflow
            if (armed && t0 - lastOvf > conf.holdMs * 1e-3) { armed = false; ++disarms; }
            if (armed) ringOne (active - 1);
        }
        else if (lastTotalUs >= conf.minParUs) ring();
    }
    // one mix piece of n frames: fn (ctx, t) for every track t, on some core; returns when all are done
    void run (int n)
    {
        if (active < 2) { for (int t = 0; t < kTracks; ++t) fn (ctx, t); return; }
        const double scale = (double) n / 64.0;
        double total = 0.0;
        for (int t = 0; t < kTracks; ++t) total += cost[t];
        pieceTotal = std::max (pieceTotal, total);
        if (conf.overflow && ! conf.spread && total <= keepUs()) { inlineWatch (scale, total); return; }   // [overflowfix]
        if (! conf.overflow && total < conf.minParUs) { inlineAll (scale); return; }
        if (conf.overflow && ! conf.spread) assignOverflow(); else assign (scale);
        const uint32_t g = gen.load (std::memory_order_relaxed) + 1;
        int forHelpers = 0;
        for (int t = 0; t < kTracks; ++t) { tk[t].store (g * 4u + (uint32_t) owner[t], std::memory_order_relaxed); forHelpers += owner[t] != 0; }
        offloaded = std::max (offloaded, forHelpers);
        remaining.store ((uint32_t) forHelpers, std::memory_order_relaxed);
        const double tp = now();
        tPub.store (tp, std::memory_order_relaxed);
        sampleNow.store (sampleBlock, std::memory_order_relaxed);
        gen.store (g, std::memory_order_seq_cst);
        ++forked;
        if (forHelpers > 0) ring();
        // the audio thread's own share
        double ta = tp;
        for (int t = 0; t < kTracks; ++t)
            if (owner[t] == 0)
            {
                fn (ctx, t);
                if (sampleBlock) { const double tb = now(); measure (t, tb - ta, scale); ta = tb; }
            }
        if (! sampleBlock) ta = now();
        mainUs += (ta - tp) * 1e6;
        if (forHelpers > 0) join (g, scale);
    }
    // end of Engine::render: the block's figures to the per-block profile (audio.c)
    void endBlock()
    {
        if (active < 2) return;
        lastTotalUs = pieceTotal; pieceTotal = 0.0;
        double hb[kMaxCores] {};
        long hf = 0;
        for (int w = 1; w <= nh; ++w)
        {
            hb[w - 1] = (double) hs[w].busyNs.exchange (0, std::memory_order_relaxed) / 1000.0;
            hf += hs[w].faults.exchange (0, std::memory_order_relaxed);
        }
        if (conf.overflow && offloaded > 0) { lastOvf = t0; if (! armed) { armed = true; ++arms; } }   // [overflow] hysteresis
        audio_mc_block (active, mainUs, hb, nh, steals, lates, wakeMax * 1e6, forked, hf, offloaded, wakes, arms, disarms);
        arms = disarms = 0;
        totalSteals += steals; totalLates += lates; totalForked += forked;
    }
    long stealCount() const { return totalSteals; }            // tests
    long lateCount() const { return totalLates; }
    long forkedCount() const { return totalForked; }
    long helperTracks() const { long n = 0; for (int w = 1; w <= nh; ++w) n += hs[w].tracks.load(); return n; }

private:
    struct alignas(64) Helper
    {
        pthread_t th {};
        bool started = false;
        Pool* self = nullptr;
        int w = 0, roleNo = 0;                                // roleNo: audio_help<roleNo> (its core)
        std::atomic<int> ready { 0 };
        std::atomic<int> sleeping { 0 };
        std::atomic<uint32_t> bell { 0 };                     // its futex word (one per helper: wake one, not all)
        std::atomic<uint32_t> ack { 0 };
        std::atomic<long long> busyNs { 0 };
        std::atomic<long> tracks { 0 };                       // tracks it rendered (tests)
        std::atomic<long> faults { 0 };                       // page faults (minor + major) while rendering
        std::atomic<double> wake { 0.0 };                     // publish -> start of the newest piece it took (s)
        unsigned mask = 0;                                    // its allowed cores (0 = unknown)
        int ftz = -1;
    };

    Fn fn = nullptr;
    void* ctx = nullptr;
    Config conf;
    Helper hs[kMaxCores];
    int nh = 0, active = 1;                                   // active: the audio thread's copy of want
    std::atomic<int> want { 1 }, adopted { 1 };               // [overflowfix] UI -> audio thread (cores), and back
    std::atomic<uint32_t> blocksBegun { 0 };
    // UI: 1 core, then wait until a block began on 1 core (the audio thread no longer touches helpers / config), or
    // until nothing has begun a block for 50 ms (not rendering)
    void quiesce()
    {
        if (nh == 0 && want.load() == 1) return;               // no helpers: the audio thread never left 1 core
        want.store (1, std::memory_order_seq_cst);
        const uint32_t b0 = blocksBegun.load (std::memory_order_seq_cst);
        uint32_t b = b0;
        double last = now();
        // two block starts after the store: the second one began after the block that may have read the old want ended
        while (adopted.load (std::memory_order_acquire) != 1 || blocksBegun.load (std::memory_order_acquire) - b0 < 2)
        {
            timespec ts { 0, 200000 }; nanosleep (&ts, nullptr);
            const uint32_t b2 = blocksBegun.load();
            const double tn = now();
            if (b2 != b) { b = b2; last = tn; }
            else if (tn - last > 0.05) break;
        }
    }
    std::atomic<bool> stopping { false };
    alignas(64) std::atomic<uint32_t> gen { 0 };
    alignas(64) std::atomic<uint32_t> remaining { 0 };
    std::atomic<int> mainSleeping { 0 };
    alignas(64) std::atomic<uint32_t> tk[kTracks] {};
    std::atomic<double> tPub { 0.0 };
    std::atomic<bool> sampleNow { false };
    // audio thread only
    float cost[kTracks] {};                                   // us per 64 frames, smoothed
    int owner[kTracks] {};
    double t0 = 0.0, deadline = 0.0, mainUs = 0.0, wakeMax = 0.0, lastTotalUs = 0.0, pieceTotal = 0.0;
    int steals = 0, lates = 0, forked = 0, offloaded = 0, wakes = 0, arms = 0, disarms = 0;
    bool armed = false;                                       // [overflow] hysteresis
    double lastOvf = -1e9;
    double budgetUs = 1451.0;
    float keepUs() const { return conf.keepUs >= 0.0f ? conf.keepUs : (float) (budgetUs * conf.keepPct / 100.0); }
    long totalSteals = 0, totalLates = 0, totalForked = 0;
    uint32_t blockNo = 0;
    bool sampleBlock = false;
    long spinIters = 1000;
    double nsPerIter = 1.0, clockCostNs = 0.0;
    static constexpr float kStickUs = 15.0f;

    void calibrate()
    {
        const double a = now();
        for (int i = 0; i < 2000; ++i) (void) now();
        const double b = now();
        clockCostNs = (b - a) / 2000.0 * 1e9;
        const long iters = 200000;
        std::atomic<uint32_t> probe { 0 };
        const double c = now();
        for (long i = 0; i < iters; ++i) { if (probe.load (std::memory_order_acquire) == 0xffffffffu) break; relax(); }
        const double d = now();
        nsPerIter = (d - c) / (double) iters * 1e9;
        if (nsPerIter < 0.1) nsPerIter = 0.1;
        spinIters = conf.overflow ? 0 : (long) (conf.spinUs * 1000.0 / nsPerIter);   // [overflow] no spin
    }
    void stopFrom (int first)
    {
        bool any = false;
        for (int w = first; w < kMaxCores; ++w) any |= hs[w].started;
        if (! any) return;
        if (first <= 1) stopping.store (true);
        else for (int w = first; w < kMaxCores; ++w) hs[w].ready.store (-1);   // a partial stop: those helpers quit
        for (int k = 0; k < 3; ++k) for (int w = first; w < kMaxCores; ++w) if (hs[w].started) { hs[w].bell.fetch_add (1); futexWake (hs[w].bell); }
        for (int w = first; w < kMaxCores; ++w)
            if (hs[w].started) { ringUntilJoined (hs[w]); hs[w].started = false; }
        stopping.store (false);
    }
    void ringUntilJoined (Helper& h)
    {
        h.bell.fetch_add (1); futexWake (h.bell);
        pthread_join (h.th, nullptr);
    }
    void ring() { for (int w = 1; w <= nh; ++w) ringOne (w); }
    void ringOne (int w)
    {
        auto& h = hs[w];
        h.bell.fetch_add (1, std::memory_order_seq_cst);
        if (h.sleeping.load (std::memory_order_seq_cst)) { futexWake (h.bell); ++wakes; }
    }
    // [overflowfix] scale = this piece's frames / 64 (was 1.0: a short piece between two steps read as a whole block's
    // cost, so the per-64-frame costs were too low and the OVERFLOW prediction never passed keep %)
    void inlineAll (double scale)
    {
        double ta = now();
        const double t1 = ta;
        for (int t = 0; t < kTracks; ++t)
        {
            fn (ctx, t);
            if (sampleBlock) { const double tb = now(); measure (t, tb - ta, scale); ta = tb; }
        }
        if (! sampleBlock) ta = now();
        mainUs += (ta - t1) * 1e6;
    }
    // [overflowfix] OVERFLOW, predicted to fit: the audio thread renders the tracks itself but watches the clock (the
    // unit's block cost is spiky: note starts, M.TMP / GRAIN voices; last block's costs miss those). Before each track:
    // time used in this block so far + the predicted rest > keep -> the tracks not yet rendered are handed to the
    // preferred helper (core 3) and shared with it (claims), then joined. Every track is timed (the clock is read
    // anyway), so the costs follow every block.
    void inlineWatch (double scale, double total)
    {
        const double cap = keepUs();
        double ta = now();
        const double t1 = ta;
        double rest = total * scale, predDone = 0.0;
        // [opt] every track timed only in the cost-sampling blocks (1 of 4, as run() does); in the others the overrun
        // check runs every 4th track: 17 clock reads a block -> 5 (each one a system call on the unit's 3.0 kernel)
        const bool timeEach = sampleBlock;
        for (int t = 0; t < kTracks; ++t)
        {
            if (t > 0 && (timeEach || (t & 3) == 0))
            {
                if (! timeEach) ta = now();
                const double el = (ta - t0) * 1e6, done = (ta - t1) * 1e6;
                // a dear block runs dear on most tracks: the rest is scaled by how far this block's tracks so far ran
                // over their prediction (1..4x, once there is enough to judge)
                const double rate = predDone > 20.0 ? std::min (4.0, std::max (1.0, done / predDone)) : 1.0;
                if (rest * rate >= kMinOffloadUs && el + rest * rate > cap) { mainUs += done; offloadRest (t, scale); return; }
            }
            rest -= cost[t] * scale; predDone += cost[t] * scale;
            fn (ctx, t);
            if (timeEach)
            {
                const double tb = now();
                measure (t, tb - ta, scale);
                ta = tb;
            }
        }
        if (! timeEach) ta = now();
        mainUs += (ta - t1) * 1e6;
    }
    void offloadRest (int from, double scale)
    {
        const int w = active - 1;                             // helper 2 = core 3 (or the only one)
        const uint32_t g = gen.load (std::memory_order_relaxed) + 1;
        int k = 0;
        for (int t = 0; t < kTracks; ++t)
        {
            const bool off = t >= from;
            owner[t] = off ? w : 0;
            tk[t].store (g * 4u + (uint32_t) (off ? w : 0), std::memory_order_relaxed);
            k += off;
        }
        offloaded = std::max (offloaded, k);
        remaining.store ((uint32_t) k, std::memory_order_relaxed);
        tPub.store (now(), std::memory_order_relaxed);
        sampleNow.store (true, std::memory_order_relaxed);
        gen.store (g, std::memory_order_seq_cst);
        ++forked;
        ringOne (w);
        stealFrom (w, g, scale, false);                       // share the rest from the other end (not a steal)
        join (g, scale);
    }
    static constexpr double kMinOffloadUs = 30.0;             // not worth a wake-up below this
    void measure (int t, double s, double scale)
    {
        const float us = (float) (s * 1e6 / scale);
        cost[t] = cost[t] == 0.0f ? us : 0.5f * (cost[t] + us);
    }
    void assign (double scale)
    {
        (void) scale;
        if (conf.spread) { for (int t = 0; t < kTracks; ++t) owner[t] = t % active; return; }
        int order[kTracks];
        for (int t = 0; t < kTracks; ++t) order[t] = t;
        for (int i = 1; i < kTracks; ++i)                     // largest cost first (insertion sort, 16 items)
            for (int j = i; j > 0 && cost[order[j]] > cost[order[j - 1]]; --j) std::swap (order[j], order[j - 1]);
        float load[kMaxCores] {};
        for (int w = 1; w < active; ++w)                      // a helper starts late by its wake-up time
        {
            const float wk = (float) (hs[w].wake.load (std::memory_order_relaxed) * 1e6);
            load[w] = wk > 200.0f ? 200.0f : wk;
        }
        for (int i = 0; i < kTracks; ++i)
        {
            const int t = order[i];
            int best = 0;
            for (int w = 1; w < active; ++w) if (load[w] < load[best]) best = w;
            const int prev = owner[t] < active ? owner[t] : 0;
            const int w = load[prev] <= load[best] + kStickUs ? prev : best;
            owner[t] = w;
            load[w] += cost[t];
        }
    }
    // [overflow] the audio thread keeps what fits in keepUs (its previous tracks first, then by cost, largest first);
    // the rest go to the preferred helper (core 3) while it fits there too, then the other, then the least loaded
    void assignOverflow()
    {
        int order[kTracks];
        for (int t = 0; t < kTracks; ++t) order[t] = t;
        auto before = [this] (int a, int b)
        {
            const bool ma = owner[a] == 0, mb = owner[b] == 0;
            if (ma != mb) return ma;
            return cost[a] > cost[b];
        };
        for (int i = 1; i < kTracks; ++i)
            for (int j = i; j > 0 && before (order[j], order[j - 1]); --j) std::swap (order[j], order[j - 1]);
        const float cap = keepUs();
        const int pref = active - 1, other = active == 3 ? 1 : pref;           // helper 2 = core 3 (or the only one)
        float load[kMaxCores] {};
        int rest[kTracks], nr = 0;
        for (int i = 0; i < kTracks; ++i)
        {
            const int t = order[i];
            if (load[0] + cost[t] <= cap) { owner[t] = 0; load[0] += cost[t]; }
            else rest[nr++] = t;
        }
        for (int i = 0; i < nr; ++i)
        {
            const int t = rest[i];
            const int prev = owner[t] >= 1 && owner[t] < active ? owner[t] : 0;
            int w;
            if (prev != 0 && load[prev] + cost[t] <= cap) w = prev;                // sticky on its helper
            else if (load[pref] + cost[t] <= cap) w = pref;
            else if (load[other] + cost[t] <= cap) w = other;
            else { w = 0; for (int k = 1; k < active; ++k) if (w == 0 || load[k] < load[w]) w = k; }
            owner[t] = w;
            load[w] += cost[t];
        }
    }
    void stealFrom (int w, uint32_t g, double scale, bool isSteal = true)
    {
        for (int t = kTracks - 1; t >= 0; --t)
        {
            uint32_t e = g * 4u + (uint32_t) w;
            if (tk[t].load (std::memory_order_relaxed) != e) continue;
            if (! tk[t].compare_exchange_strong (e, g * 4u + 3u, std::memory_order_acq_rel)) continue;
            const double a = now();
            fn (ctx, t);
            const double b = now();
            if (sampleBlock || ! isSteal) measure (t, b - a, scale);
            mainUs += (b - a) * 1e6;
            if (isSteal) ++steals;
            remaining.fetch_sub (1, std::memory_order_acq_rel);
        }
    }
    void join (uint32_t g, double scale)
    {
        const bool shared = conf.force;                       // helpers may sit on this core: never spin
        const double tp = tPub.load (std::memory_order_relaxed);
        const double wakeS = conf.wakeUs * 1e-6;
        bool late = false;
        unsigned spins = 0;
        while (remaining.load (std::memory_order_acquire) != 0)
        {
            if (shared || (++spins & 63u) == 0)
            {
                const double tn = now();
                for (int w = 1; w <= nh; ++w)
                    if (tn > deadline || (hs[w].ack.load (std::memory_order_acquire) != g && tn - tp > wakeS)) stealFrom (w, g, scale);
                const uint32_t r = remaining.load (std::memory_order_acquire);
                if (r == 0) break;
                if (shared || tn > deadline)
                {   // only tracks a helper is rendering now are left: sleep until it is done (bounded slices)
                    if (tn > deadline && ! late) { late = true; ++lates; }
                    mainSleeping.store (1, std::memory_order_seq_cst);
                    if (remaining.load (std::memory_order_seq_cst) == r) futexWait (remaining, r, 100000);
                    mainSleeping.store (0, std::memory_order_relaxed);
                }
            }
            relax();
        }
        for (int w = 1; w <= nh; ++w)
        {
            const double wk = hs[w].wake.load (std::memory_order_relaxed);
            if (wk > wakeMax) wakeMax = wk;
        }
        foldHelperCosts (scale);
    }

    static void* helperMain (void* arg)
    {
        auto& h = *static_cast<Helper*> (arg);
        char role[16];
        std::snprintf (role, sizeof role, "audio_help%d", h.roleNo);
#ifdef __linux__
        { char nm[16]; std::snprintf (nm, sizeof nm, "sp16-ahelp%d", h.roleNo); prctl (PR_SET_NAME, nm, 0, 0, 0); }   // 15 chars max
#endif
        thread_role (role);
        setFtz();
        threads_lock_stack();                                 // stack pages present and locked before the first piece
        h.ftz = ftzOn();
        h.mask = threads_self_mask();
        h.ready.store (1);
        h.self->helperLoop (h);
        return nullptr;
    }
    void helperLoop (Helper& h)
    {
        uint32_t seen = gen.load (std::memory_order_acquire);
        const int w = h.w;
        while (true)
        {
            uint32_t g = gen.load (std::memory_order_acquire);
            for (long s = spinIters; g == seen && s > 0 && ! stopping.load (std::memory_order_relaxed); --s)
            {
                relax();
                g = gen.load (std::memory_order_acquire);
            }
            if (stopping.load() || h.ready.load (std::memory_order_relaxed) < 0) break;
            if (g == seen)
            {   // park until the next bell (beginBlock / a publish while parked / stop)
                const uint32_t b = h.bell.load (std::memory_order_seq_cst);
                h.sleeping.store (1, std::memory_order_seq_cst);
                if (gen.load (std::memory_order_seq_cst) == seen && ! stopping.load() && h.ready.load() > 0) futexWait (h.bell, b, 0);
                h.sleeping.store (0, std::memory_order_relaxed);
                continue;
            }
            seen = g;
            const double ts = now();
            h.wake.store (ts - tPub.load (std::memory_order_relaxed), std::memory_order_relaxed);
            h.ack.store (g, std::memory_order_release);
            const bool sample = sampleNow.load (std::memory_order_relaxed);
            double ta = ts;
            for (int t = 0; t < kTracks; ++t)
            {
                uint32_t e = g * 4u + (uint32_t) w;
                if (tk[t].load (std::memory_order_relaxed) != e) continue;
                if (! tk[t].compare_exchange_strong (e, g * 4u + 3u, std::memory_order_acq_rel)) continue;
                fn (ctx, t);
                h.tracks.fetch_add (1, std::memory_order_relaxed);
                if (sample) { const double tb = now(); measureHelper (t, tb - ta); ta = tb; }
                if (remaining.fetch_sub (1, std::memory_order_seq_cst) == 1 && mainSleeping.load (std::memory_order_seq_cst)) futexWake (remaining);
            }
            if (! sample) ta = now();
            h.busyNs.fetch_add ((long long) ((ta - ts) * 1e9), std::memory_order_relaxed);
#ifdef __linux__
            {   // its page faults since the last piece (the audio thread's getrusage does not see this thread)
                rusage ru {};
                if (getrusage (RUSAGE_THREAD, &ru) == 0)
                {
                    const long f = ru.ru_minflt + ru.ru_majflt;
                    if (lastFaults[w] >= 0 && f > lastFaults[w]) h.faults.fetch_add (f - lastFaults[w], std::memory_order_relaxed);
                    lastFaults[w] = f;
                }
            }
#endif
        }
    }
    // a helper's cost sample: written into hcost (the audio thread folds it in at its next assign)
    void measureHelper (int t, double s) { hcost[t].store ((float) (s * 1e6), std::memory_order_relaxed); hfresh[t].store (true, std::memory_order_release); }
    long lastFaults[kMaxCores] { -1, -1, -1 };                // helper w only
    std::atomic<float> hcost[kTracks] {};
    std::atomic<bool> hfresh[kTracks] {};
    // the audio thread folds the helpers' samples of the piece just joined in (all of them are done)
    void foldHelperCosts (double scale)
    {
        for (int t = 0; t < kTracks; ++t)
            if (hfresh[t].exchange (false, std::memory_order_acquire)) measure (t, hcost[t].load (std::memory_order_relaxed) * 1e-6, scale);
    }
};
}
