// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [midifx] MIDI FX: real-time, non-destructive note effects per track (RS7000 / RM1x "play effects", Elektron /
// Ableton MIDI effects). Design + effect list + how to add one: docs/MIDI_FX.md. JUCE-free (Mac tests compile it bare).
//
// Pipeline (audio thread, Engine::process serial event stage - never in the multicore renderJob):
//   sources (sequencer steps, pads, MIDI in)  ->  per-track chain: slot 1 -> 2 -> 3  ->  engine sinks (voice / plug-in /
//   MIDI out), placed at their sample offsets between the mix pieces.
// A track whose three slots are NONE (and whose queues are empty) is not touched: the engine keeps its old code path
// (multicore bit-identity with MIDI FX off).
//
// Events (Ev): a note-on with its length in samples (len > 0: every sink ends it itself, so a generated note can never
// stick) or len < 0 = held until the Off with the same id (live pads / MIDI in). The source note's voice data (step
// locks etc.) rides along as an opaque payload copy (the pattern snapshot it came from may be gone when a repeat plays).
// Timing: offsets inside the block; later events wait in the slot's fixed queue as COUNTDOWNS - in steps (synced: a
// tempo change, Link or a loop wrap needs nothing special) or in samples (ms values) - decremented every block,
// playing or stopped (pad echoes / a latched arp run while stopped).
// STOP flushes (queues dropped, arp sequencer notes released); a pattern / scene change lets them ring; a slot set to
// another type (or NONE / BYPASS) gets fresh state, but what it already queued still plays through the later slots.
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <new>
#include "../fx/Units.h"                // [uipolish] value text style

namespace mfx
{
constexpr int kSlots = 3;                 // MIDI FX1 / FX2 / FX3 per track (user 2026-11-30: as the sample FX rows)
constexpr int kParams = 12;               // knobs 1-6 + SHIFT layer 6
constexpr int kPayBytes = 232;            // engine payload (vc::StepOverrides, static_assert in Engine.h)
constexpr int kQueue = 48;                // future events per slot
constexpr int kBlockMax = 96;             // events per slot per block (fan-out cap: the rest are dropped + counted)
constexpr int kMergedMax = 256;           // chain outputs of all tracks in one block
constexpr int kStateBytes = 6144;        // effect state (ARP: held notes with payloads)
constexpr int kMaxUid = 32;
constexpr int kScenes = 64;               // banks A-D: every scene keeps its own MIDI FX (scene recall)

enum : uint8_t { On = 0, Off = 1 };
enum : uint8_t { FromSeq = 1, FromLive = 2, Keyed = 0x80 };   // Ev::src ([globalkey] Keyed: already in the playing key)

struct Ev
{
    int32_t off = 0;                      // sample offset in the current block
    int32_t len = -1;                     // On: samples (> 0), < 0 = held until its Off
    uint32_t id = 0;                      // pairs an Off with its On
    uint8_t kind = On, key = 60, vel = 100, src = 0;
    uint8_t key0 = 60;                    // key at the source: the sink transposes by key - key0
    uint8_t track = 0;
    alignas (8) unsigned char pay[kPayBytes];
};

// sync table (steps = 16ths): 1/32 .. 1/2 with triplets and dotted values, ascending
constexpr int kSyncN = 13;
inline double syncSteps (int i)
{
    static const double s[kSyncN] = { 0.5, 2.0 / 3.0, 0.75, 1.0, 4.0 / 3.0, 1.5, 2.0, 8.0 / 3.0, 3.0, 4.0, 16.0 / 3.0, 6.0, 8.0 };
    return s[i < 0 ? 0 : i >= kSyncN ? kSyncN - 1 : i];
}
inline const char* syncName (int i)
{
    static const char* s[kSyncN] = { "1/32", "1/16T", "1/32D", "1/16", "1/8T", "1/16D", "1/8", "1/4T", "1/8D", "1/4", "1/2T", "1/4D", "1/2" };
    return s[i < 0 ? 0 : i >= kSyncN ? kSyncN - 1 : i];
}

struct Rng { uint32_t s = 0x2545f491u; uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
             int below (int n) { return n <= 1 ? 0 : (int) (next() % (uint32_t) n); } };

// per block, per track
struct Ctx
{
    int n = 64;                           // block length
    double sps = 5512.5;                  // samples per step (16th) now
    double pos = 0.0;                     // monotonic step position at the block start (free-running while stopped)
    double pass = 0.0;                    // the pattern position (steps in the current pass; stopped = pos): SWING phase
    int64_t t0 = 0;                       // absolute sample count at the block start
    bool playing = false, started = false;
    int keyRoot = -1; bool keyMinor = false;   // MASTER KEY (-1 off): scale-aware pitch steps
    uint32_t* nextId = nullptr;
    uint32_t newId() const { return ++*nextId; }
};

// scale-aware transposition: `deg` scale degrees of the MASTER KEY's major / natural minor scale from `key` (a key off
// the scale first snaps down onto it); chromatic semitones without a key. -1 = out of 0..127.
inline int stepPitch (int key, int deg, int root, bool minor)
{
    if (root < 0) { const int k = key + deg; return k < 0 || k > 127 ? -1 : k; }
    static const int maj[7] = { 0, 2, 4, 5, 7, 9, 11 }, mnr[7] = { 0, 2, 3, 5, 7, 8, 10 };
    const int* sc = minor ? mnr : maj;
    const int rel = key - root;
    int oct = (int) std::floor (rel / 12.0), pc = rel - oct * 12, d = 0;
    for (int i = 0; i < 7; ++i) if (sc[i] <= pc) d = i;
    int td = d + deg, o2 = oct + (int) std::floor (td / 7.0);
    td -= (int) std::floor (td / 7.0) * 7;
    const int k = root + o2 * 12 + sc[td];
    return k < 0 || k > 127 ? -1 : k;
}

// the future events of one slot (countdowns relative to the current block start)
struct Queue
{
    struct Q { Ev e; double wait; bool synced; };
    Q q[kQueue];
    int n = 0, drops = 0;
    void clear() { n = 0; }
    void push (const Ev& e, double wait, bool synced)
    {
        if (n >= kQueue)
        {   // full: an Off always gets in (no stuck note) - it replaces the On that waits longest
            if (e.kind != Off) { ++drops; return; }
            int w = -1; double wm = -1e300;
            for (int i = 0; i < n; ++i) if (q[i].e.kind == On && q[i].wait > wm) { wm = q[i].wait; w = i; }
            if (w < 0) { ++drops; return; }
            q[w] = { e, wait, synced }; ++drops; return;
        }
        q[n++] = { e, wait, synced };
    }
    void elapse (double samples, double steps) { for (int i = 0; i < n; ++i) q[i].wait -= q[i].synced ? steps : samples; }
};

class Emit
{
public:
    Emit (Ev* o, int cap_, Queue& q_, const Ctx& c_) : out (o), cap (cap_), q (q_), c (c_) {}
    // at `x` samples from the block start (>= n: queued in samples)
    void at (const Ev& e, double x)
    {
        if (x < 0.0) x = 0.0;
        if (x < c.n - 1e-9) put (e, (int) (x + 1e-6 < c.n ? x + 1e-6 : c.n - 1));
        else q.push (e, x, false);
    }
    // at `s` steps from the block start (>= the block: queued in steps)
    void atSteps (const Ev& e, double s)
    {
        if (s < 0.0) s = 0.0;
        const double x = s * c.sps;
        if (x < c.n - 1e-9) put (e, (int) (x + 1e-6 < c.n ? x + 1e-6 : c.n - 1));
        else q.push (e, s, true);
    }
    void now (const Ev& e) { put (e, e.off); }
    int count() const { return n; }
    Ev* events() const { return out; }
    int drops = 0;
    const Ctx& ctx() const { return c; }
    void put (const Ev& e, int off)
    {
        if (n >= cap) { if (e.kind == Off) { for (int i = n - 1; i >= 0; --i) if (out[i].kind == On) { out[i] = e; out[i].off = off; break; } } ++drops; return; }
        out[n] = e; out[n].off = off; ++n;
    }
private:
    Ev* out; int cap, n = 0;
    Queue& q;
    const Ctx& c;
};

struct Param { const char* name; int lo, hi, def; const char* const* names; };   // names: value list (nullptr = numbers)

struct Def
{
    int uid = 0;                          // never changes (saved projects store it... by tree name, uid orders the picker)
    const char* treeName = "";            // stored type name
    const char* name = "";                // picker caption / page name ("NOTE ECHO")
    const char* rowName = "";             // TRACK MENU row ("ECHO")
    int numParams = 0;
    Param params[kParams] {};
    int stateBytes = 0;
    void (*init) (void* st) = nullptr;                                     // placement-construct the state
    void (*process) (void* st, const int32_t* p, const Ctx& c, Rng& rng, const Ev* in, int nin, Emit& em) = nullptr;
    void (*stop) (void* st) = nullptr;                                     // transport STOP (optional)
    void (*mute) (void* st) = nullptr;                                     // [ringout] the track was muted, MUTE = RING OUT (optional): no more notes from the sequencer's than their own lengths give
    void (*format) (char* out, int k, int v, const int32_t* all) = nullptr;   // value text (nullptr = numbers / names)
    int (*icon) (float x, float y) = nullptr;                              // stand-in while there is none in src/fxicons.h for the uid (docs/ADDING_FX.md, Icon)
    // knob k shown on the page? (e.g. ECHO TIME vs MS by SYNC) - nullptr = every named param
    bool (*shown) (int k, const int32_t* all) = nullptr;
    void (*summary) (char* out, const int32_t* all) = nullptr;            // TRACK MENU row text after the name ("UP", "x4")
};

// ---- registry (one file per effect: mfx/ours/*.h, tools/gen_registry.sh writes mfx/ours/_All.h) ----
struct Registry
{
    const Def* defs[kMaxUid] {};
    int n = 0;
    static Registry& get() { static Registry r; return r; }
    void add (const Def* d)
    {
        if (n >= kMaxUid) return;
        int i = n++;
        while (i > 0 && defs[i - 1]->uid > d->uid) { defs[i] = defs[i - 1]; --i; }   // ordered by uid
        defs[i] = d;
    }
    const Def* byName (const char* tn) const
    {
        if (tn == nullptr || ! *tn) return nullptr;
        for (int i = 0; i < n; ++i) if (! std::strcmp (defs[i]->treeName, tn)) return defs[i];
        return nullptr;
    }
    int indexOf (const Def* d) const { for (int i = 0; i < n; ++i) if (defs[i] == d) return i; return -1; }
};
struct Registrar { explicit Registrar (const Def* d) { Registry::get().add (d); } };

inline void defaults (const Def* d, int32_t* p)
{
    for (int k = 0; k < kParams; ++k) p[k] = d != nullptr && k < d->numParams ? d->params[k].def : 0;
}
inline void valueText (char* o, int cap, const Def* d, int k, int32_t v, const int32_t* all)
{
    if (d == nullptr || k >= d->numParams) { if (cap > 0) o[0] = 0; return; }
    const auto& p = d->params[k];
    if (d->format != nullptr) { char b[24] {}; d->format (b, k, v, all); fxunits::tidy (b, sizeof b); std::snprintf (o, (size_t) cap, "%s", b); return; }   // [uipolish] C2
    if (p.names != nullptr && v >= p.lo && v <= p.hi) { std::snprintf (o, (size_t) cap, "%s", p.names[v - p.lo]); return; }
    std::snprintf (o, (size_t) cap, "%d", (int) v);
}

inline void sortEvents (Ev* e, int n)     // by offset, an Off before an On at the same sample; stable
{
    for (int i = 1; i < n; ++i)
        for (int j = i; j > 0; --j)
        {
            const Ev& a = e[j - 1]; const Ev& b = e[j];
            if (b.off < a.off || (b.off == a.off && b.kind == Off && a.kind == On)) { Ev x = e[j]; e[j] = e[j - 1]; e[j - 1] = x; } else break;
        }
}

// ---- one slot / one track ----
struct Slot
{
    const Def* def = nullptr;
    int32_t p[kParams] {};
    Queue queue;
    Rng rng;
    uint32_t seed = 1;
    alignas (16) unsigned char st[kStateBytes];
    void setType (const Def* d)
    {
        def = d; rng.s = seed;              // the queue is NOT cleared: what this slot already sent rings on (scene recall)
        if (d != nullptr && d->init != nullptr) d->init (st);
    }
};

struct Chain
{
    Slot slot[kSlots];
    bool any() const { for (const auto& s : slot) if (s.def != nullptr) return true; return false; }
    bool pending() const { for (const auto& s : slot) if (s.queue.n > 0) return true; return false; }
};

// UI -> audio parameter hand-off: per SCENE, track and slot the type index (registry index + 1, 0 = NONE) and the 12
// values (scene recall: the engine reads the playing scene's set). Single writer (UI); the audio thread reads every block.
struct Shared
{
    std::atomic<int> type[kScenes][16][kSlots] {};
    std::atomic<int32_t> val[kScenes][16][kSlots][kParams] {};
    std::atomic<int> keyRoot { -1 };
    std::atomic<bool> keyMinor { false };
    std::atomic<int> uiScene { 0 };                       // the scene the UI shows (live-note routing)
    std::atomic<uint32_t> gen { 1 };                      // bumped by every UI write: the audio thread reloads then only
};

// live notes from the UI thread (pads) to the audio thread
struct Live { uint8_t track, on, key, vel; int16_t cents; int8_t slice; uint8_t kind; };   // kind 0 sample/plugin, 1 MIDI
template <typename T, int N>
struct Ring
{
    T buf[N];
    std::atomic<int> head { 0 }, tail { 0 };
    bool push (const T& v)
    {
        const int h = head.load (std::memory_order_relaxed), nx = (h + 1) % N;
        if (nx == tail.load (std::memory_order_acquire)) return false;
        buf[h] = v; head.store (nx, std::memory_order_release); return true;
    }
    bool pop (T& v)
    {
        const int t = tail.load (std::memory_order_relaxed);
        if (t == head.load (std::memory_order_acquire)) return false;
        v = buf[t]; tail.store ((t + 1) % N, std::memory_order_release); return true;
    }
};

// all 16 chains + the scratch of one block (audio thread)
class Host
{
public:
    Shared shared;                                        // UI writes
    Ring<Live, 256> live;                                 // UI -> audio (pads)
    std::atomic<uint32_t> activeMask { 0 };               // audio publishes: tracks whose chain is not NONE (UI routing)
    std::atomic<int> dropCount { 0 };

    Host() { for (int t = 0; t < 16; ++t) for (int s = 0; s < kSlots; ++s) chain[t].slot[s].seed = 0x9E3779B9u * (uint32_t) (t * kSlots + s + 1) | 1u; }

    // UI thread: type (nullptr = NONE) + values of one slot of scene sc
    void setSlot (int sc, int t, int s, const Def* d, const int32_t* v)
    {
        if (sc < 0 || sc >= kScenes || t < 0 || t >= 16 || s < 0 || s >= kSlots) return;
        for (int k = 0; k < kParams; ++k) shared.val[sc][t][s][k].store (v != nullptr ? v[k] : 0, std::memory_order_relaxed);
        shared.type[sc][t][s].store (d != nullptr ? Registry::get().indexOf (d) + 1 : 0, std::memory_order_release);
        shared.gen.fetch_add (1, std::memory_order_release);
    }
    void setSlot (int t, int s, const Def* d, const int32_t* v) { setSlot (0, t, s, d, v); }   // tests: scene 1
    void setUiScene (int sc) { shared.uiScene.store (sc >= 0 && sc < kScenes ? sc : 0); }
    void setKey (int root, bool minor) { shared.keyMinor.store (minor); shared.keyRoot.store (root); shared.gen.fetch_add (1); }
    // [globalkey] audio thread, after beginBlock: GLOBAL KEY on = the chains run in its WRITTEN IN key (the stage after them
    // moves their notes to the playing key)
    void ctxKey (int root, bool minor) { ctx.keyRoot = root; ctx.keyMinor = minor; }
    bool active (int t) const { return t >= 0 && t < 16 && (activeMask.load (std::memory_order_relaxed) >> t & 1u) != 0; }
    // UI side: does track t route its notes through the chain (decided from what the UI wrote, no audio round trip)
    bool wanted (int t) const
    {
        if (t < 0 || t >= 16) return false;
        const int sc = shared.uiScene.load();
        for (int s = 0; s < kSlots; ++s) if (shared.type[sc][t][s].load() != 0) return true;
        return false;
    }

    // ---- audio thread ----
    // block start: new types / values, countdowns advanced by the previous block. Returns the mask of tracks to run.
    uint32_t beginBlock (int n, double sps, double clockPos, bool playing, uint32_t noteTracks, int scene = 0, double passPos = -1.0)
    {
        const bool started = playing && ! wasPlaying;
        if (playing) pos = clockPos;                          // the clock's (monotonic) position: Link / beat-lock pulls and
                                                              // jumps move the ARP grid and the SWING phase with it
        stopped = wasPlaying && ! playing;
        wasPlaying = playing;
        ctx.n = n; ctx.sps = sps > 1.0 ? sps : 1.0; ctx.pos = pos; ctx.pass = playing && passPos >= 0.0 ? passPos : pos; ctx.t0 = t0; ctx.playing = playing; ctx.started = started;
        ctx.keyRoot = shared.keyRoot.load (std::memory_order_relaxed); ctx.keyMinor = shared.keyMinor.load (std::memory_order_relaxed);
        ctx.nextId = &nextId;
        if (started || stopped) hot = 0xffffu;
        for (int t = 0; t < 16; ++t)
            if (hot >> t & 1u)                                    // [optaudio] the others: no type, nothing queued
            for (auto& sl : chain[t].slot)
            {
                sl.queue.elapse (prevN, prevSteps);
                if (started) sl.rng.s = sl.seed;                  // reproducible from every PLAY
                if (stopped) { sl.queue.clear(); if (sl.def != nullptr && sl.def->stop != nullptr) sl.def->stop (sl.st); }
            }
        nIn = 0; nMerged = 0;
        const uint32_t g = shared.gen.load (std::memory_order_acquire);
        if (g == loadedGen && scene == loadedScene && noteTracks == loadedTracks)
        {   // nothing new from the UI: keep the types / values (no per-block reload of ~600 atomics); queues may empty
            uint32_t run = 0;
            for (int t = 0; t < 16; ++t) if ((hot >> t & 1u) && (chain[t].any() || chain[t].pending())) run |= 1u << t;
            hot = run;                                            // [optaudio] only a reload / flushTrack brings one back
            return run & noteTracks;
        }
        loadedGen = g; loadedTracks = noteTracks;
        return loadScene (scene, noteTracks);
    }
    uint32_t typeChanged = 0;              // tracks whose slot type changed (the engine releases their held MIDI notes)
    uint32_t loadedGen = 0, loadedTracks = 0;
    int loadedScene = -1;
    // the playing scene's types / values (every block; again right after a scene hand-over in the block). A slot whose
    // type changes gets fresh state; its queue (notes it already made) rings on through the slots after it.
    uint32_t loadScene (int scene, uint32_t noteTracks)
    {
        const int sc = scene >= 0 && scene < kScenes ? scene : 0;
        loadedScene = scene; hot = 0xffffu;
        uint32_t run = 0, act = 0;
        auto& reg = Registry::get();
        for (int t = 0; t < 16; ++t)
        {
            auto& ch = chain[t];
            for (int s = 0; s < kSlots; ++s)
            {
                auto& sl = ch.slot[s];
                const int ix = shared.type[sc][t][s].load (std::memory_order_acquire);
                const Def* d = ix > 0 && ix <= reg.n ? reg.defs[ix - 1] : nullptr;
                if (d != sl.def) { if (sl.def != nullptr) typeChanged |= 1u << t; sl.setType (d); }   // [midifx 2026-12-14] held voices of the old type: released by the engine
                for (int k = 0; k < kParams; ++k) sl.p[k] = shared.val[sc][t][s][k].load (std::memory_order_relaxed);
            }
            if (ch.any()) act |= 1u << t;
            if ((ch.any() || ch.pending()) && (noteTracks >> t & 1u)) run |= 1u << t;
        }
        activeMask.store (act, std::memory_order_relaxed);
        return run;
    }
    // an input note of this block (offset order per track is kept by sorting in run())
    void input (const Ev& e) { if (nIn < kMergedMax) in[nIn++] = e; else dropCount.fetch_add (1, std::memory_order_relaxed); }
    // run every chain in `mask` over this block's inputs; the outputs (all tracks) sorted by offset -> merged()
    void run (uint32_t mask)
    {
        for (int t = 0; t < 16; ++t)
        {
            if (! (mask >> t & 1u)) continue;
            int m = 0;
            for (int i = 0; i < nIn; ++i) if (in[i].track == t && m < kBlockMax) bufA[m++] = in[i];
            sortEvents (bufA, m);
            const Ev* cur = bufA; int nc = m;
            Ev* bufs[2] = { bufB, bufC };
            int which = 0;
            for (int s = 0; s < kSlots; ++s)
            {
                auto& sl = chain[t].slot[s];
                Emit em (bufs[which], kBlockMax, sl.queue, ctx);
                int w = 0;                                    // due queue entries first (outputs of this slot)
                for (int i = 0; i < sl.queue.n; ++i)
                {
                    auto& q = sl.queue.q[i];
                    const double x = q.synced ? q.wait * ctx.sps : q.wait;
                    if (x < ctx.n - 1e-9) em.put (q.e, x <= 0.0 ? 0 : (int) (x + 1e-6 < ctx.n ? x + 1e-6 : ctx.n - 1));
                    else sl.queue.q[w++] = q;
                }
                sl.queue.n = w;
                if (sl.def != nullptr && sl.def->process != nullptr) sl.def->process (sl.st, sl.p, ctx, sl.rng, cur, nc, em);
                else for (int i = 0; i < nc; ++i) em.now (cur[i]);
                sortEvents (em.events(), em.count());
                if (em.drops) dropCount.fetch_add (em.drops, std::memory_order_relaxed);
                cur = em.events(); nc = em.count();
                which ^= 1;
            }
            for (int i = 0; i < nc && nMerged < kMergedMax; ++i) { merged[nMerged] = cur[i]; merged[nMerged].track = (uint8_t) t; ++nMerged; }
        }
        // inputs of a track whose chain went off in this block (scene hand-over): out as they are (an Off must arrive)
        for (int i = 0; i < nIn; ++i)
            if (! (mask >> (in[i].track & 15) & 1u) && nMerged < kMergedMax) merged[nMerged++] = in[i];
        sortEvents (merged, nMerged);
    }
    // block end: the clock of the next block's countdowns
    void endBlock()
    {
        prevN = ctx.n; prevSteps = ctx.n / ctx.sps;
        pos += prevSteps; t0 += ctx.n;
    }
    // one track's chain dropped (TRACK TYPE change, hold, MIDI all-off): queues cleared, effect state reset
    void flushTrack (int t)
    {
        if (t < 0 || t >= 16) return;
        hot |= 1u << t;
        for (auto& sl : chain[t].slot) { sl.queue.clear(); sl.setType (sl.def); }
    }
    // [ringout] track t was muted with MUTE = RING OUT: no step notes come in any more, what the chain has queued rings on
    void muteTrack (int t) { for (auto& sl : chain[t & 15].slot) if (sl.def != nullptr && sl.def->mute != nullptr) sl.def->mute (sl.st); }
    int inputCount() const { return nIn; }
    const Ev* merged_() const { return merged; }
    int mergedCount() const { return nMerged; }
    Ev* mergedMut() { return merged; }
    const Ctx& context() const { return ctx; }
    // negative SHIFT of the sequencer's notes (steps, <= 0): the clock plays the track's steps this much early
    double seqShiftSteps (int t) const;
    Chain chain[16];
    uint32_t hot = 0xffffu;                               // [optaudio] tracks with a type or queued notes (beginBlock)

private:
    Ctx ctx;
    uint32_t nextId = 0x40000000u;
    double pos = 0.0, prevN = 0.0, prevSteps = 0.0;
    int64_t t0 = 0;
    bool wasPlaying = false, stopped = false;
    Ev in[kMergedMax], bufA[kBlockMax], bufB[kBlockMax], bufC[kBlockMax], merged[kMergedMax];
    int nIn = 0, nMerged = 0;
};
}

// the effects (each registers itself)
#include "ours/_All.h"

namespace mfx
{
// SHIFT (mfx/ours/Shift.h) with a negative value: the sequencer plays the track that many steps early (SeqCore Clock)
inline double Host::seqShiftSteps (int t) const
{
    double s = 0.0;
    for (const auto& sl : chain[t].slot)
        if (sl.def != nullptr && sl.def->uid == shiftfx::kUid) s += shiftfx::earlySteps (sl.p, ctx.sps);
    return s < -1.0 ? -1.0 : s;
}
}
