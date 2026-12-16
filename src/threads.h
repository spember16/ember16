/* [pretest] Thread roles: every thread we create says what it is (thread_role("audio") as the first thing in its
 * body), and the role map decides its scheduling policy, priority / nice and allowed cores. The map is a setting
 * (sp16app_settings.xml threadMap="audio=fifo:80:1-3;worker=other:10:3", entries override the defaults below one by
 * one; threadMap="off" = change nothing, only log), so a wrong guess about the unit is a settings fix.
 *
 * Why: the unit's start-up (apl_start) sets IRQ / thread affinities and sched_rt_runtime_us = -1 and, per the
 * freesp16 notes, may leave every process on core 0; our app set no affinity at all, so the UI, X, the audio thread
 * and the panel could all share core 0. Design: UI on core 0, audio on cores 1-3.
 *
 * Entry syntax: <role>=<policy>:<value>:<cores>; policy fifo | rr (value = priority 1..99) or other | batch (value =
 * nice -20..19); cores = a list like 0 / 1-3 / 0,3 (clamped to the online cores; none left = all online cores).
 * Every apply reads the result back from the kernel and logs it (one line per thread); a refusal (EPERM, EINVAL) is
 * logged and the thread runs on as it was. All calls are cheap; thread_role is meant for thread start, never the
 * audio loop itself. */
#ifndef SP16_THREADS_H
#define SP16_THREADS_H
#ifdef __cplusplus
extern "C" {
#endif

/* [gpu] gpu = the GPU GRAPHICS GL thread (juce/app/GpuView.h), core 0 with the UI */
#define THREADS_DEFAULT_MAP \
    "ui=other:0:0;gpu=other:0:0;audio=fifo:80:1;capture=fifo:80:2;audio_watch=other:0:0,3;panel_rx=other:-5:2,3;panel_tx=other:-5:2,3;" \
    "strip=other:-5:2,3;midi_in=other:-5:2,3;midi_out=other:-5:2,3;sync=other:0:2,3;worker=other:10:0,3;monitor=other:10:0,3;" \
    "audio_help1=fifo:79:2;audio_help2=fifo:79:3;netaudio=fifo:60:2,3"
/* [vban] netaudio = the NETWORK AUDIO sender (juce/app/Vban.h): FIFO 60 on cores 2-3, below audio (80) and the helpers
 * (79), off the UI core; it sleeps 1 ms between passes. As `worker` (nice 10, cores 0,3) wired arrival had a 7-16 ms
 * tail (2026-12-12, PC capture). */
/* [multicore] audio_help1 / audio_help2: the multi-core audio helpers (juce/app/MultiCore.h, setting audioCores), one
 * core each, below the audio thread (80) and the capture thread (80, core 2: it runs ~20 us per period) */
/* [unitfix] panel / strip / MIDI threads are SCHED_OTHER (nice -5) on cores 2-3: on the unit (run 2026-11-27) the
 * panel reader spun at FIFO 72 and owned core 2 (RT throttling off); run 2 with them at OTHER kept the lamps alive.
 * The readers now block (src/panel.c); a FIFO thread that still spins is demoted by threads_watchdog(). */

typedef struct {
    int policy;          /* 0 other, 1 fifo, 2 rr, 3 batch */
    int value;           /* priority (fifo / rr) or nice (other / batch) */
    unsigned cores;      /* bit mask, bit 0 = core 0; 0 = leave as it is */
} thread_spec_t;

/* the user's map (NULL / "" = defaults only, "off" = no changes); before any thread starts. Returns the number of
 * user entries taken (-1 = a malformed entry, logged and skipped). */
int threads_configure(const char *map);
/* spec of a role in a map string (defaults first, then `map`); 1 = found. Pure (Mac test). */
int threads_parse_role(const char *map, const char *role, thread_spec_t *out);
/* "1-3" / "0,3" -> mask (0 on a syntax error); mask -> "0,2-3" */
unsigned threads_parse_cores(const char *s);
void threads_format_cores(unsigned mask, char *buf, int len);
/* the calling thread takes the role; logs one line (what the kernel then reports). 0 = applied, -1 = refused or off */
int thread_role(const char *role);
/* mlockall: "all" = MCL_CURRENT | MCL_FUTURE, "current" = MCL_CURRENT (the app's default), "off"; logs VmLck / VmRSS
 * before and after. MCL_FUTURE locks every later thread stack whole (8 MB each by default) */
int threads_mlock(const char *mode);
long threads_mlock_new(void);
#include <stddef.h>
long threads_mlock_scan(const char *maps, int (*lockfn)(const void *, size_t));   /* [unitfix3] testable core */         /* [unitfix3] lock regions allocated since (not thread stacks); bytes newly locked */
/* one log line: online cores, sched_rt_runtime_us / period, every core's governor and frequency (read only) */
void threads_log_system(void);
/* one log line per thread of the process (/proc/self/task: name, policy, priority, nice, allowed cores) */
void threads_dump(const char *why);
/* [unitfix] spin watchdog: call about once a second (monitor thread). Every SCHED_FIFO / SCHED_RR thread of the
 * process that used >= 80 % of a core since the last call (>= 500 ms) with no voluntary context switch (it never
 * blocked) is set to SCHED_OTHER and logged. Returns the number demoted this call. No-op without /proc. */
int threads_watchdog(void);
/* the rule, pure (Mac test): cpu_s of wall_s used, vcsw voluntary switches in that time; 1 = spinning */
int threads_spin_judge(double cpu_s, double wall_s, long vcsw);
/* cores the kernel reports online (mask) */
unsigned threads_online(void);
/* [multicore] the cores a role ends up on (its map cores & online; all online when none of them is, as thread_role
 * does); 0 = unknown (threadMap=off or no such role) */
unsigned threads_role_mask(const char *role);
/* [multicore] the calling thread's allowed cores (0 = unknown: no affinity on this OS) */
unsigned threads_self_mask(void);
/* [multicore] the calling thread's stack: 96 KB below the caller touched and mlock()ed (memLock != off) */
void threads_lock_stack(void);
/* [multicore] lock (and populate) one range now - a buffer about to be handed to the audio side (memLock != off);
 * 0 = locked, -1 = off / refused */
int threads_mlock_range(const void *p, size_t n);

#ifdef __cplusplus
}
// C++ users (JUCE thread bodies) get a weak no-op: the app links src/threads.c, whose real thread_role wins; Mac
// tests that compile a header with a thread body but not threads.c still link.
extern "C" __attribute__((weak)) int thread_role(const char *) { return -1; }
extern "C" __attribute__((weak)) unsigned threads_role_mask(const char *) { return 0; }      /* [multicore] */
extern "C" __attribute__((weak)) unsigned threads_self_mask(void) { return 0; }
extern "C" __attribute__((weak)) void threads_lock_stack(void) {}
extern "C" __attribute__((weak)) int threads_mlock_range(const void *, size_t) { return -1; }
extern "C" __attribute__((weak)) long threads_mlock_new(void) { return -1; }
#endif
#endif
