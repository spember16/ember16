// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [midi] MIDI IN / OUT core: plain C++17 (no JUCE, no ALSA) so it is tested on the Mac (tools/midi_test.cpp).
//
// Threads and who calls what:
//   audio thread  : Engine::process -> OutCore::blockBegin / stepAt / noteAt / trackStepAt / blockEnd (clock, transport,
//                   MIDI-track notes; timestamped, lock-free, no allocation), drains Link::toEngine (MIDI-in notes)
//   UI thread     : OutCore::uiNoteOn / uiNoteOff / uiSend (pad hits on MIDI tracks, knob CCs), Config writes
//   MIDI-in thread: InRouter::channelMessage (notes/CC -> tracks), OutCore::thruSend (soft thru / merge)
//   sender thread : OutCore::pump (merges the three queues by time, applies MIDI OUT MODE + PROJECT SETTING (MIDI OUT)
//                   switches, note-off bookkeeping) -> Sink (ALSA sequencer on the unit, a recorder in the Mac test)
//
//            F2/F8/FA/FB/FC only from the port chosen in SYNC SOURCE SELECT (0x2d = 0xf2 DIN / 0xf3 USB).
//            start/stop/continue 0x11000101, song position 0x11000103 (also for forwarded realtime).
//            0x11000004 = IN channel map; 0x110001nn = the same for MIDI OUT. MIDI OUT MODE (DIN) = 0x2a, 0x110 + choice
//            (OUT, OUT + MIDI IN, OUT + USB IN, THRU (MIDI IN), THRU (USB IN)); choice 3 turns the kernel's DIN
//   The project keeps the switches: ProjectData > MidiSettingData > Input / Output {bUseClock, bUseStartStop,
//   bUseNoteCC, bUseSongPosition, channelNo[16] (0..15, -1 = off; default track n -> channel n)}.
#pragma once
#include "../BlockLen.h"   // [lowlat]
#include "MidiInCc.h"                                          // [midiincc] stock CC table, feedback guard
#include "XyOutCore.h"                                         // [xyout] XY pad -> CCs
#include "../GlobalKey.h"                                      // [globalkey] live notes through the key stage
#include <algorithm>                                     // [leanings] std::max
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#if defined (__linux__)
#include <linux/futex.h>
#include <cerrno>
#include <cstdio>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include "../FutexT64.h"                                   // [t64] futex_time64 on the 64-bit time_t (hf) build
#else
#include <condition_variable>
#include <mutex>
#include <thread>
#endif

namespace midi
{
inline double monoNow()                                   // CLOCK_MONOTONIC seconds (steady_clock on Linux / macOS)
{
    return std::chrono::duration<double> (std::chrono::steady_clock::now().time_since_epoch()).count();
}

// [midiicons] status-bar MIDI IN / OUT icons (skin p0104_ccin / p0105_ccout, on / off). Stock 1.60
// POSITION / START / CONTINUE / STOP with 1) sets a 3-tick countdown; the icon is on while it runs (~150 ms).
// Ours: the sender / MIDI-in threads bump a counter (relaxed atomic, no lock); the UI's ActivityLamp holds the icon
// on for kActivityHold after the last change. Clock (and active sensing) never light it (IN: UNVERIFIED, same rule).
inline bool activityByte (uint8_t status) { return status != 0xF8 && status != 0xFE; }
constexpr double kActivityHold = 0.15;
struct ActivityLamp                                       // UI thread
{
    uint32_t seen = 0; double until = 0.0; bool lit = false;
    bool tick (uint32_t count, double now, double hold = kActivityHold)   // true when lit changed (repaint)
    {
        if (count != seen) { seen = count; until = now + hold; }
        const bool on = now < until;
        if (on == lit) return false;
        lit = on; return true;
    }
};

// [opt A4] Sender thread wake-up. Linux: a futex word (waker: one FUTEX_WAKE syscall, no lock; sleeper: FUTEX_WAIT_BITSET
// with an absolute CLOCK_MONOTONIC deadline, the same clock and precision as the clock_nanosleep it replaces). Other
// systems (the Mac test): mutex + condition variable.
struct SenderWake
{
    std::atomic<uint32_t> seq { 0 };
    static_assert (sizeof (std::atomic<uint32_t>) == sizeof (uint32_t), "futex word");
#if defined (__linux__)
    void wake()
    {
        seq.fetch_add (1);
        syscall (sp16t64::futexNr, reinterpret_cast<uint32_t*> (&seq), FUTEX_WAKE | FUTEX_PRIVATE_FLAG, 1, nullptr, nullptr, 0);
    }
    std::atomic<bool> futexBroken { false };             // the kernel refused FUTEX_WAIT_BITSET: old 1 ms sleeps
    void waitUntil (double until, uint32_t seen)        // returns at `until` (monotonic s), on wake(), or spuriously
    {
        struct timespec ts;
        if (until < 0.0) until = 0.0;
        if (! futexBroken.load())
        {
            ts.tv_sec = (time_t) until;
            ts.tv_nsec = (long) ((until - (double) ts.tv_sec) * 1e9);
            if (ts.tv_nsec >= 1000000000L) { ts.tv_sec += 1; ts.tv_nsec -= 1000000000L; }
            const long r = syscall (sp16t64::futexNr, reinterpret_cast<uint32_t*> (&seq), FUTEX_WAIT_BITSET | FUTEX_PRIVATE_FLAG, seen, &ts, nullptr, FUTEX_BITSET_MATCH_ANY);
            if (r == 0 || errno == ETIMEDOUT || errno == EAGAIN || errno == EINTR) return;
            futexBroken.store (true);                    // never spin a real-time thread: fall back below
            std::fprintf (stderr, "[sp16-mod] app: MIDI out: futex wait unavailable (errno %d), 1 ms sleeps\n", errno);
        }
        // the pre-opt behaviour: sleep at most 1 ms (new events are picked up within 1 ms)
        struct timespec now;
        clock_gettime (CLOCK_MONOTONIC, &now);
        const double cap = (double) now.tv_sec + now.tv_nsec / 1e9 + 0.001, u = until < cap ? until : cap;
        ts.tv_sec = (time_t) u;
        ts.tv_nsec = (long) ((u - (double) ts.tv_sec) * 1e9);
        clock_nanosleep (CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, nullptr);
    }
#else
    std::mutex mx; std::condition_variable cv;
    void wake() { { std::lock_guard<std::mutex> l (mx); seq.fetch_add (1); } cv.notify_one(); }
    // macOS condition-variable timeouts carry ~1 ms of timer leeway: wait on the condition until 1.5 ms before the
    // deadline, then sleep the exact rest (a wake in that tail waits for it; Mac test builds only)
    static std::chrono::steady_clock::time_point at (double s)
    {
        return std::chrono::steady_clock::time_point (std::chrono::duration_cast<std::chrono::steady_clock::duration> (std::chrono::duration<double> (s)));
    }
    void waitUntil (double until, uint32_t seen)
    {
        {
            std::unique_lock<std::mutex> l (mx);
            if (cv.wait_until (l, at (until - 0.0015), [&] { return seq.load() != seen; })) return;
        }
        if (seq.load() == seen) std::this_thread::sleep_until (at (until));
    }
#endif
};

// Single producer, single consumer, fixed size (N power of two), lock-free.
template <typename T, int N>
struct SpscRing
{
    static_assert ((N & (N - 1)) == 0, "N must be a power of two");
    T buf[N];
    std::atomic<uint32_t> head { 0 }, tail { 0 };
    bool push (const T& v)
    {
        const uint32_t h = head.load (std::memory_order_relaxed);
        if (h - tail.load (std::memory_order_acquire) >= (uint32_t) N) return false;
        buf[h & (N - 1)] = v;
        head.store (h + 1, std::memory_order_release);
        return true;
    }
    bool empty() const { return tail.load (std::memory_order_acquire) == head.load (std::memory_order_acquire); }
    bool pop (T& v)
    {
        const uint32_t t = tail.load (std::memory_order_relaxed);
        if (t == head.load (std::memory_order_acquire)) return false;
        v = buf[t & (N - 1)];
        tail.store (t + 1, std::memory_order_release);
        return true;
    }
};

enum Origin : uint8_t { Own = 0, FromDin = 1, FromUsb = 2 };
enum { PortDin = 0, PortUsb = 1, NumPorts = 2 };
enum DinMode { DinOut = 0, DinOutPlusMidiIn, DinOutPlusUsbIn, DinThruMidiIn, DinThruUsbIn };   // stock order (0x110 + n)
enum UsbMode { UsbOut = 0, UsbOutPlusMidiIn };                                                 // 0x120 / 0x121

// Settings every MIDI thread reads. Written on the UI thread (project load, UTILITY), read anywhere.
struct Config
{
    // PROJECT SETTING (MIDI IN) / (MIDI OUT): 0 CLOCK, 1 START/STOP/CONTINUE, 2 NOTE/CC, 3 SONG POSITION
    std::atomic<bool> in[4] { { true }, { true }, { true }, { true } };
    std::atomic<bool> out[4] { { true }, { true }, { true }, { true } };
    std::atomic<int8_t> chIn[16], chOut[16];               // channel 0..15 per track, -1 = off
    std::atomic<int> dinMode { DinOut }, usbMode { UsbOut };
    std::atomic<int> followPort { -1 };                    // SYNC SOURCE SELECT: PortDin / PortUsb, -1 = not MIDI
    std::atomic<bool> inToMidiTracks { true };             // [stockgaps2] UTILITY MIDI IN TO MIDI TRACKS (ours; OFF = stock)
    std::atomic<bool> scaleMode { false };                 // pads in SCALE mode (pad-mode owner sets it); [stockgaps] no longer
                                                           // gates MIDI IN notes 24..72 (stock plays them in every pad mode)
    std::atomic<int> bendRangeCents { 200 };               // stock pitch bend range 200 / 400 / 1200 cents (UNVERIFIED source)
    // [midiincc] MIDI IN control (docs/MIDI_IN.md): track types (midiin::Mode, the UI keeps them), pitch bend only in
    // touch strip PITCH mode, a scene / pattern switch waiting (UI) or a CC 32 not yet handled by the UI (sent != done):
    // notes / CC / bend are dropped meanwhile (stock). echo = our feedback guard (OutCore marks, InRouter checks).
    std::atomic<int8_t> mode[16] {};
    std::atomic<bool> bendOn { true }, switchQueued { false };
    // [motionrec] REC + PLAY (the UI sets it every tick): MIDI / AS-1 tracks pass their channel's CCs and pitch bend to
    // the UI thread (InCc / InPitchBend with cents / note = 1: CC page slots + motion lanes), and a SAMPLE track's bend
    // is copied there too (its PITCH lane); otherwise stock's rules alone
    std::atomic<uint32_t> recMotion { 0 };   // [motionswitch] bit per track
    std::atomic<uint32_t> bankSent { 0 }, bankDone { 0 };
    std::atomic<uint32_t> bendReset { 0 };                 // +1 = the engine zeroes every track's bend (UI: load, strip mode)
    std::atomic<uint32_t> routedMask { 0 };                // [multitrack] MIDI tracks whose notes go to a plug-in (NOTES TO)
    // [bugfix] tracks that play notes (MIDI / AS-1 / PLUGIN: TrackOut::playsNotes): their MIDI IN note-offs are per key
    // (a chord releases every key); SAMPLE tracks keep stock's one-held-note release (routeNoteToTrack)
    std::atomic<uint32_t> noteMask { 0 };
    midiin::EchoGuard echo;
    // [quantfx3] live quantize / REC of MIDI IN notes (PadModes::midiIn, UI thread): while liveRoute, note on / off of
    // the uiNoteMask tracks go to Link::toUi instead of the engine (the UI sets both every tick). noteEcho = our own
    // note-ons (OutCore marks, value 0 = any velocity): an incoming copy within 200 ms is not recorded.
    std::atomic<bool> liveRoute { false };
    std::atomic<uint32_t> uiNoteMask { 0xffffu };
    midiin::EchoGuard noteEcho;
    bool switching() const { return switchQueued.load() || bankSent.load() != bankDone.load(); }
    Config() { for (int t = 0; t < 16; ++t) { chIn[t].store ((int8_t) t); chOut[t].store ((int8_t) t); } }
};

// [midiguides] A MIDI track's lockable controller slots (step locks / guide parameters), packed in one word so the audio
// thread reads them without locks. Slot j: 0 = PITCH BEND (lock id 0x05 = stock 0x85), 1 = AFTER TOUCH (0x07 = 0x87),
// 2..5 = CC1 PARAM3..6 (0x0d..0x10 = 0x8d..0x90), 6..11 = CC2 PARAM1..6 (0x11..0x16 = 0x91..0x96).
// [midicc34] 12..17 = CC3 PARAM1..6, 18..23 = CC4 PARAM1..6 (ours): their step locks are the StepData lane words 26..37
// (lane j - 12, id byte 0xff, SeqCore.h), handed to stepLocks as StepParams::fxLane (kCcLaneBase + value).
// Word: kind bits 0..2 | hires bit 3 | a bits 4..10 | b bits 11..17 | ACTIVE bit 18.
enum SlotKind { SlotNone = 0, SlotCc7 = 1, SlotCc14 = 2, SlotNrpn = 3, SlotBend = 4, SlotPressure = 5 };
constexpr int kSlots = 24;
constexpr int kStockSlots = 12;                            // [midicc34] slots with a stock lock id (slotLockId)
constexpr int32_t kCcLaneBase = 0x10000000;                // [midicc34] = seq::kCcLaneBase
// [midicc34] where a CC page's data lives in TrackData > MidiTrackData: stock's MidiCc1Data / MidiCc2Data, ours for CC3 /
// CC4 (same property names: paramNCcNo / paramNValue / paramNActive + the guide's sp16ParamN*; stock ignores the node,
// the re-save sidecar carries it). A track without our node reads the defaults below (CC numbers no stock default uses,
// values 0, ACTIVE off): MIDI CC3 = 16 17 18 19 80 81 (general purpose 1-6), CC4 = 82 83 91 93 11 12; TORAIZ AS-1 CC3 =
// 102..107 (LP / HP filter cutoff, resonance, key, velocity), CC4 = 43 44 45 46 (AMP envelope A D S R) 69 77 (osc levels).
inline const char* ccNodeName (int page)
{
    return page == 1 ? "MidiCc1Data" : page == 2 ? "MidiCc2Data" : page == 3 ? "Sp16MidiCc3Data" : "Sp16MidiCc4Data";
}
inline int defaultCcNo (int page, int k, bool as1)
{
    static const int m[2][6] = { { 16, 17, 18, 19, 80, 81 }, { 82, 83, 91, 93, 11, 12 } },
                     a[2][6] = { { 102, 103, 104, 105, 106, 107 }, { 43, 44, 45, 46, 69, 77 } };
    if (page < 3 || page > 4 || k < 0 || k > 5) return 0;
    return as1 ? a[page - 3][k] : m[page - 3][k];
}
inline int32_t laneLock (int32_t x, int32_t noLock) { return x >= kCcLaneBase - 0x200000 && x < kCcLaneBase + 0x200000 ? x - kCcLaneBase : noLock; }
constexpr uint32_t kSlotActive = 1u << 18;
inline int slotLockId (int j) { return j == 0 ? 0x05 : j == 1 ? 0x07 : 0x0b + j; }
// [midiguides] a step lock of a hi-res slot (range above 127) is stored in stock's units 0..127 (stock shows and plays
// the lock word as a plain CC value: emulator 2026-11-26, a 12384 lock read "12384" on stock's CC #28 dock), spread
// over the slot's range when it plays: lock 0 = lo, 127 = hi
inline int lockToWire (int l, int lo, int hi)
{
    l = l < 0 ? 0 : l > 127 ? 127 : l;
    return lo + (l * (hi - lo) + 63) / 127;
}
inline int wireToLock (int v, int lo, int hi) { return hi > lo ? ((v - lo) * 127 + (hi - lo) / 2) / (hi - lo) : 0; }
inline uint32_t packSlot (int kind, bool hires, int a, int b)
{
    return (uint32_t) (kind & 7) | (hires ? 8u : 0u) | (uint32_t) (a & 0x7f) << 4 | (uint32_t) (b & 0x7f) << 11;
}
// the messages for value v (Cc7 0..127, Cc14 / Nrpn 0..16383, Bend 0..16383 = -8192..8191 + 8192, Pressure 0..127) on
// channel ch: up to 4 messages of len[i] bytes (3, pressure 2). NRPN: 99 MSB, 98 LSB, 6 value (MSB), 38 value LSB
// when hires; a 14-bit CC: MSB then LSB.
inline int encodeSlot (uint32_t w, int v, int ch, uint8_t m[4][3], int len[4])
{
    const int kind = (int) (w & 7u), a = (int) (w >> 4 & 0x7f), b = (int) (w >> 11 & 0x7f);
    const bool hi = (w & 8u) != 0;
    const uint8_t st = (uint8_t) (0xB0 | (ch & 15));
    if (v < 0) v = 0;
    if (v > 16383) v = 16383;
    int n = 0;
    auto put = [&] (uint8_t s, int d1, int d2, int l) { m[n][0] = s; m[n][1] = (uint8_t) (d1 & 0x7f); m[n][2] = (uint8_t) (d2 & 0x7f); len[n] = l; ++n; };
    const int v7 = v > 127 ? 127 : v;
    switch (kind)
    {
        case SlotCc7: put (st, a, v7, 3); break;
        case SlotCc14: put (st, a, v >> 7, 3); put (st, b, v & 0x7f, 3); break;
        case SlotNrpn: put (st, 99, a, 3); put (st, 98, b, 3); if (hi) { put (st, 6, v >> 7, 3); put (st, 38, v & 0x7f, 3); } else put (st, 6, v7, 3); break;
        case SlotBend: put ((uint8_t) (0xE0 | (ch & 15)), v & 0x7f, v >> 7, 3); break;
        case SlotPressure: put ((uint8_t) (0xD0 | (ch & 15)), v7, 0, 2); break;
        default: break;
    }
    return n;
}

// A MIDI track's own note data (TrackData > MidiTrackData > MidiNoteData), snapshot for the audio thread.
struct TrackOut
{
    std::atomic<bool> isMidi { false };
    // [plugnotes] a PLUGIN track: plays the MIDI note path (pads, SCALE, chords, MIDI IN, MIDI FX, its note data here)
    // but its notes go to the track's plug-in (Engine), never out on DIN / USB; no CC / MIXER output (isMidi stays false)
    std::atomic<bool> plug { false };
    bool playsNotes() const { return isMidi.load (std::memory_order_relaxed) || plug.load (std::memory_order_relaxed); }
    // [multitrack] NOTES TO (docs/PLUGIN_MULTITRACK_DESIGN.md): a MIDI track whose notes go into PLUGIN track A's plug-in
    // on channel c: route = A * 16 + c (+ kRouteDead when A cannot take them: no PLUGIN track there, a loop). -1 = MIDI
    // OUT (stock). Any route >= 0 keeps the track off DIN / USB (notes, CCs, MIXER, bank / program), a dead one too.
    static constexpr int kRouteDead = 0x100;
    std::atomic<int16_t> route { -1 };
    bool routed() const { return route.load (std::memory_order_relaxed) >= 0; }
    std::atomic<uint8_t> note1 { 60 }, velocity { 100 };
    std::atomic<int8_t> note2 { 0 }, note3 { 0 }, note4 { 0 };   // chord intervals in semitones from note1, 0 = OFF
    // [stockgaps] SEQUENCE knob 6 TRANSPOSE (stock SequencerData `transpose`, -24..+24, MIDI / AS-1 tracks; addendum p.50:
    // "shift the entire NOTE outputted from a MIDI track"): added to every note the track makes - steps (and their NOTE
    // locks), pads, SCALE / DRUM MAP pads, MIDI IN - BEFORE the MIDI FX chain; a note pushed outside 0..127 is not sent
    std::atomic<int8_t> transpose { 0 };
    std::atomic<uint16_t> lengthQ { 4 };                         // length in quarter steps (stock shows value * 0.25)
    std::atomic<uint32_t> slot[kSlots] {};                       // [midiguides] packSlot | kSlotActive
    std::atomic<int32_t> base[kSlots] {};                        // [midiguides] the track's own value (wire units)
    std::atomic<uint32_t> range[kSlots] {};                      // [midiguides] lo | hi << 14 (wire units)
    // [midimixer] MIDI MIXER (VOLUME / PAN / SEND as CCs, mix/MidiMix.h): CC number per knob (-1 = OFF), the track's
    // value in wire units 0..127 (-1 = not set: nothing is sent), and a generation the UI bumps to have every set value
    // sent again (project load). The audio thread sends on change only (OutCore::mixTick).
    std::atomic<int16_t> mixCc[3] { { 7 }, { 10 }, { 91 } };
    std::atomic<int16_t> mixVal[3] { { -1 }, { -1 }, { -1 } };
    std::atomic<uint32_t> mixGen { 0 };
};

// ---------------------------------------------------------------------------------------------------------------------
// MIDI IN -> tracks
struct InEvent                 // to the engine (audio thread) through Link::toEngine
{
    uint8_t track;             // 0..15
    uint8_t type;              // InNoteOn, InNoteOff, InAllOff, InPitchBend, InPressure, InCc
    uint8_t velocity;          // note on: 1..127; pressure / cc value
    uint8_t note;              // incoming note number (pressure: -1 -> 255 = channel pressure); cc number
    int16_t cents;             // note on: pitch offset (SCALE mode); pitch bend: cents
    uint8_t flags = 0;         // [quantfx3] kOwnEcho: a note-on that matches one of our own MIDI OUT notes (never REC'd)
    static constexpr uint8_t kOwnEcho = 1;
};
enum { InNoteOn = 0, InNoteOff, InAllOff, InPitchBend, InPressure, InCc };

struct InSink { virtual ~InSink() = default; virtual void event (const InEvent& e) = 0; };

// [stockgaps2] MIDI IN notes reaching a MIDI / AS-1 track (ours; stock 1.60 drops them: its translator plays SAMPLE
// tracks only). on = the UTILITY switch now. A note-off goes where its note-on went, so switching while a key is held
// leaves no hanging note. true = let the event through.
struct MidiTrackInGate
{
    bool passed[16][128] {};
    bool allow (int track, int note, bool noteOn, bool on)
    {
        if (track < 0 || track > 15) return true;
        bool& p = passed[track][note & 127];
        if (noteOn) { p = on; return on; }
        const bool was = p; p = false; return was;
    }
    void allOff (int track) { if (track >= 0 && track < 16) for (auto& p : passed[track]) p = false; }
};

// [stockgaps] MIDI IN notes 24..72 on a sample track: the pitch offset (cents) stock gives the hit, by the track's TIME
// STRETCH (0 OFF, 1 RESMPL, 2 M.TMP); `cents` = (note - 48) * 100 as InRouter emits it
inline int inPitchCents (int cents, int stretch)
{
    if (stretch == 1) return 0;
    if (stretch == 2) return cents < -1200 ? -1200 : cents > 1200 ? 1200 : cents;
    return cents;
}

//  - NOTE/CC (MIDI IN) off: notes, CC and pitch bend are ignored.
//  - notes 0..15 on ANY channel play tracks 1..16 (original pitch) unless that track's IN channel is off.
//  - notes 24..72 on a track's IN channel play that track pitched, note 48 = original pitch, (note-48) semitones;
//    (-24..+24), M.TMP = the same clamped to -12..+12, RESMPL = 0 (original pitch) -> inPitchCents below (the engine
//    applies it: it knows the track's mode). Stock plays SAMPLE tracks only (track mode check vt+0x40 == 0); ours also
//    sends the note out on a MIDI track (note1 + note - 48), an extra kept from the MIDI work.
//    counted; the track is released by the note that started it last, or when the count runs out.
//  - [midiincc] (docs/MIDI_IN.md) CC 120 / 123 on a track's channel: all off for that track, also with NOTE/CC off.
//    Other CCs: only the stock table's numbers (midiin::ccTarget) on the track types their handler takes, passed on
//    as InCc to the UI thread (MidiInControl); CC 0 / 32 = scene / pattern select. While a switch waits
//    (Config::switching) notes, CC and bend are dropped.
//  - pitch bend on a SAMPLE track's channel, touch strip in PITCH mode: midiin::bendCents (stock rounding).
//  - pressure (channel / poly): stock ignores. [leanings] ours: InPressure = the track's value 0..127 (largest of its
//    channel pressure and the poly pressure of its held keys) while it holds a MIDI note; 0 when the last key is let go
//    (or CC 120 / 123). The engine drives the track's aftertouch with it (mod::Bus::setMidiPressure).
class InRouter
{
public:
    explicit InRouter (Config& c) : cfg (c) {}

    // one channel message (status 0x80..0xEF); returns the number of events produced
    int channelMessage (const uint8_t* b, int n, InSink& sink)
    {
        if (n < 2 || b[0] < 0x80 || b[0] >= 0xF0) return 0;
        const int st = b[0] & 0xF0, ch = b[0] & 0x0F, d1 = b[1] & 0x7F, d2 = n > 2 ? b[2] & 0x7F : 0;
        // work with NOTE/CC (MIDI IN) DISABLE (they come before the table and its NOTE/CC check)
        // Ours (deliberate): note-offs and CC 120 / 123 still pass, so a key held across the switch cannot hang.
        if (st == 0xB0 && (d1 == 120 || d1 == 123) && n > 2) return allOff (ch, d1, sink);
        if (((st == 0x90 && d2 > 0) || st == 0xB0 || st == 0xE0) && cfg.switching()) return 0;
        if (! cfg.in[2].load()) return 0;
        int made = 0;
        auto emit = [&] (int t, uint8_t type, int vel, int note, int cents)
        {
            InEvent e { (uint8_t) t, type, (uint8_t) vel, (uint8_t) note, (int16_t) cents };
            sink.event (e); ++made;
        };
        for (int t = 0; t < 16; ++t)                        // [leanings] CHANNEL MAPPING changed while keys were held: their
            if (const int8_t c = cfg.chIn[t].load(); c != chSeen[t])   // note-offs will not reach the track -> forget its keys
            {
                chSeen[t] = c;
                for (auto& w : keys[t]) w = 0;
                chanP[t] = 0;
                for (auto& x : polyP[t]) x = 0;
                if (sentP[t] != 0) pressure (t, emit);
            }
        const bool on = st == 0x90 && d2 > 0, off = st == 0x80 || (st == 0x90 && d2 == 0);
        if (on || off)
        {
            if (d1 < 16)
            {
                if (cfg.chIn[d1].load() < 0) return 0;
                if (on) { hold (d1, d1); keys[d1][0] |= 1u << d1; emit (d1, InNoteOn, d2, d1, 0); }
                else { if (noteOff (d1, d1)) emit (d1, InNoteOff, 0, d1, 0); keyOff (d1, d1, emit); }   // [leanings] keys
                return made;
            }
            if (d1 < 24 || d1 > 72) return 0;                                       // [stockgaps] any pad mode
            for (int t = 0; t < 16; ++t)
            {
                if (cfg.chIn[t].load() != ch) continue;
                if (on) { hold (t, d1); keys[t][d1 >> 5] |= 1u << (d1 & 31); emit (t, InNoteOn, d2, d1, (d1 - 48) * 100); }
                else { if (noteOff (t, d1)) emit (t, InNoteOff, 0, d1, 0); keyOff (t, d1, emit); }   // [leanings] keys
            }
            return made;
        }
        for (int t = 0; t < 16; ++t)
        {
            if (cfg.chIn[t].load() != ch) continue;
            if (cfg.mode[t].load() == midiin::ModeMidi && (st == 0xB0 || st == 0xE0))
            {   // [motionrec] a MIDI / AS-1 track (stock: no handler): only while REC + PLAY, raw, to the UI (MidiInControl)
                // [multitrack] NOTES TO: a routed track's pitch bend goes to its plug-in (engine, raw, note = 2)
                if (n >= 3 && st == 0xE0 && (cfg.routedMask.load (std::memory_order_relaxed) >> t & 1u)) emit (t, InPitchBend, 0, 2, d1 | (d2 << 7));
                if (n < 3 || ! (cfg.recMotion.load (std::memory_order_relaxed) >> t & 1u)) continue;
                if (st == 0xB0 && d1 < 120 && d1 != 0 && d1 != 32) emit (t, InCc, d2, d1, 1);
                else if (st == 0xE0) emit (t, InPitchBend, 0, 1, d1 | (d2 << 7));
                continue;
            }
            if (st == 0xB0)
            {   // [midiincc] the stock per-CC table (midiin::ccTarget) and its track-type gate; the UI thread applies it
                if (n < 3 || ! midiin::hasHandler (d1) || ! midiin::accepts (midiin::ccTarget (d1).t, cfg.mode[t].load())) continue;
                if (d1 == 32) cfg.bankSent.fetch_add (1);           // the switch gate holds until the UI has handled it
                emit (t, InCc, d2, d1, 0);
            }
            else if (st == 0xE0)
            {
                if (n < 3 || ! cfg.bendOn.load() || cfg.mode[t].load() != midiin::ModeSample) continue;
                emit (t, InPitchBend, 0, 0, midiin::bendCents (d1 | (d2 << 7), cfg.bendRangeCents.load()));
            }
        }
        if (st == 0xD0 || st == 0xA0)
        {   // [leanings] pressure -> the track's aftertouch (ours; stock 1.60 has no handler): only while the track holds a
            // MIDI note. Channel pressure: every track whose IN channel it is. Poly pressure: the track holding that key
            // (IN channel tracks; notes 0..15 also on track `note`, as those notes trigger it from any channel).
            for (int t = 0; t < 16; ++t)
            {
                const bool mine = cfg.chIn[t].load() == ch || (st == 0xA0 && d1 < 16 && t == d1 && cfg.chIn[t].load() >= 0);
                if (! mine || ! anyKey (t)) continue;
                if (st == 0xD0) chanP[t] = (uint8_t) d1;
                else if (key (t, d1)) polyP[t][d1] = (uint8_t) d2;
                else continue;
                pressure (t, emit);
            }
        }
        return made;
    }

private:
    Config& cfg;
    struct Held { bool on = false; int count = 0; int note = -1; } held[16];
    // [leanings] the MIDI keys each track holds (bit per note) and their pressure: channel pressure + poly per key; the
    // track's value = the largest. All on the MIDI-in thread.
    uint32_t keys[16][4] {};
    uint8_t chanP[16] {}, polyP[16][128] {}, sentP[16] {};
    int8_t chSeen[16] { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };   // Config's default mapping
    bool key (int t, int n) const { return (keys[t][n >> 5] >> (n & 31)) & 1u; }
    bool anyKey (int t) const { return (keys[t][0] | keys[t][1] | keys[t][2] | keys[t][3]) != 0; }
    template <typename Emit> void pressure (int t, Emit& emit)
    {
        int v = chanP[t];
        for (int w = 0; w < 4; ++w)
            for (uint32_t b = keys[t][w]; b != 0; b &= b - 1) v = std::max (v, (int) polyP[t][w * 32 + __builtin_ctz (b)]);
        if (v == 0 && sentP[t] == 0) return;
        sentP[t] = (uint8_t) v;
        emit (t, InPressure, v, 255, 0);
    }
    template <typename Emit> void keyOff (int t, int n, Emit& emit)   // a key let go: its poly value goes; the last key: all
    {
        if (! key (t, n)) return;
        keys[t][n >> 5] &= ~(1u << (n & 31));
        polyP[t][n] = 0;
        if (! anyKey (t)) chanP[t] = 0;
        pressure (t, emit);
    }

    int allOff (int ch, int cc, InSink& sink)                 // [midiincc] CC 120 / 123 on the tracks of that channel
    {
        int made = 0;
        for (int t = 0; t < 16; ++t)
        {
            if (cfg.chIn[t].load() != ch) continue;
            held[t] = {};
            InEvent e { (uint8_t) t, InAllOff, 0, (uint8_t) cc, 0 };
            sink.event (e); ++made;
            for (auto& w : keys[t]) w = 0;                                  // [leanings] no key held: pressure 0
            chanP[t] = 0;
            for (auto& x : polyP[t]) x = 0;
            if (sentP[t] != 0) { sentP[t] = 0; InEvent z { (uint8_t) t, InPressure, 0, 255, 0 }; sink.event (z); ++made; }
        }
        return made;
    }

    void hold (int t, int note)
    {
        auto& h = held[t];
        if (h.on) ++h.count;
        h.on = true; h.note = note;
    }
    // [bugfix] a key let go: a note-playing track (Config::noteMask) ends that key's note when the key was held (chords:
    // every key gets its Off); a SAMPLE track keeps stock's rule (release). Call before keyOff (it reads the key bit).
    bool noteOff (int t, int note)
    {
        const bool end = release (t, note);
        if ((cfg.noteMask.load (std::memory_order_relaxed) >> t) & 1u) return key (t, note);
        return end;
    }
    bool release (int t, int note)                       // true = the track's note ends now
    {
        auto& h = held[t];
        if (! h.on) return false;
        if (h.note == note) h.count = 0;
        else if (h.count > 0) { --h.count; return false; }
        h = {};
        return true;
    }
};

// [bugfix] A MIDI track's MIDI IN thru (MidiHub::event): the key each incoming note went out on, per [track][note], so its
// note-off goes out on that same key (the note-off carries no pitch, and TRANSPOSE / NOTE 1 may change while it is
// held). -1 = nothing sent. MIDI-in thread only.
struct ThruKeys
{
    int8_t key[16][128];
    ThruKeys() { clear(); }
    void clear() { for (auto& t : key) for (auto& k : t) k = -1; }
    void clear (int t) { for (auto& k : key[t & 15]) k = -1; }
    void on (int t, int note, int sent) { key[t & 15][note & 127] = (int8_t) sent; }
    int off (int t, int note) { const int k = key[t & 15][note & 127]; key[t & 15][note & 127] = -1; return k; }   // -1 = none
};

// ---------------------------------------------------------------------------------------------------------------------
// MIDI OUT
constexpr uint32_t kFromMidiIn = 0xfffffffeu;   // [quantfx3] OutEvent::id of a MIDI IN key forwarded by a MIDI track (no echo mark)
struct OutEvent
{
    double t;                  // monotonic seconds to send at (0 = now)
    uint8_t b[3];
    uint8_t len;
    uint8_t origin;            // Own / FromDin / FromUsb
    uint8_t kind;              // OutRaw, OutNoteOff (scheduled: only if still the same note), OutAllNotesOff
    uint8_t track;             // [midimixer] the track an own note belongs to (meter, per-track note-offs); 0xff none
    uint32_t id;               // own note-on and its scheduled note-off share an id (0 = none)
    uint32_t seq;              // order of events with the same time
};
enum { OutRaw = 0, OutNoteOff, OutAllNotesOff, OutSlot, OutTrackOff, OutPolyTrack, OutSoundOff, OutPolyKey };   // [stopkill] OutSoundOff   // [midiguides] OutSlot: id = slot word, b[1..2] = value
// [midimixer] OutTrackOff: the note-offs of everything `track` has sounding (MUTE / SOLO out of a MIDI track)
// [atout] OutPolyTrack: poly pressure b[2] on every note `track` has sounding now (after MIDI FX / SCALE / DRUM MAP /
// step locks: the notes really out); none sounding: the notes pressured last (a RELEASE ease after pad up). id 1 = the
// rest value (ends it: the last notes are forgotten), id 2 = forget only (nothing sent). A note-on of the track while a
// value is held gets it at once (MIDI FX notes come a few ms after the press; ARP / ECHO notes under a steady hold).

// [atpoly] OutPolyKey: poly pressure b[2] on key b[1] alone (a SCALE pad's own), id 0 = a value, 1 = the rest value (ends it),
// 2 = forget (nothing sent), 3 = the key is a pad's now (nothing sent: OutPolyTrack leaves it alone until it is let go)

struct Sink { virtual ~Sink() = default; virtual void send (int port, const uint8_t* b, int n) = 0; };

class OutCore
{
public:
    explicit OutCore (Config& c, TrackOut* tracks) : cfg (c), trk (tracks) {}

    double latencySec = 128.0 / 44100.0 + 0.001;         // [lowlat] Engine sets it from the period x periods (128 at 64 x 2)         // audio buffer + margin: events are sent when they are heard

    // ---- audio thread ----
    void blockBegin (double now, int n, double fs, double samplesPerStep)
    {
        rate = fs; spt = samplesPerStep / 6.0; sps = samplesPerStep; blockN = n; nb = 0;
        const double pred = blockT0 + prevN / fs;          // time of this block's first sample, smoothed
        if (blockT0 <= 0.0 || std::abs (now - pred) > 0.02) blockT0 = now; else blockT0 = pred + (n == 64 ? 0.02 : 1.0 - std::pow (0.98, n / 64.0)) * (now - pred);   // [lowlat] per 64 frames
        prevN = n;
    }
    void stepAt (int offset, int step)                    // the sequencer moved to `step` at this sample of the block
    {
        if (nb < kMaxB) { bounds[nb].off = offset; bounds[nb].step = step; ++nb; }
    }
    // MIDI-track note(s) at a sample of this block: up to 4 notes (chord), length in quarter steps.
    void noteAt (int offset, int ch, const uint8_t* notes, int count, int velocity, int lengthQ, int track = 0xff)
    {
        if (ch < 0 || ch > 15 || count <= 0) return;
        const double t = timeAt (offset), dur = juce_max (1, lengthQ) * 0.25 * sps / rate;
        for (int i = 0; i < count && i < 4; ++i) noteOnOff (audioQ, t, ch, notes[i], velocity, t + dur, track);
    }
    // [midifx] MIDI FX outputs: a note with its length in samples (it ends itself), or a held one (live pads / MIDI in:
    // noteOnHeld's id goes with the matching noteOffHeld; a retrigger / STOP ends it first as for every own note)
    void noteLenAt (int offset, int ch, int note, int velocity, int lenSamples, int track = 0xff)
    {
        if (ch < 0 || ch > 15) return;
        const double t = timeAt (offset);
        noteOnOff (audioQ, t, ch, note, velocity, t + (lenSamples < 1 ? 1 : lenSamples) / rate, track);
    }
    uint32_t noteOnHeld (int offset, int ch, int note, int velocity, int track = 0xff)
    {
        if (ch < 0 || ch > 15) return 0;
        const uint8_t on[3] { (uint8_t) (0x90 | ch), (uint8_t) (note & 0x7F), (uint8_t) (velocity < 1 ? 1 : velocity > 127 ? 127 : velocity) };
        const uint32_t id = ++noteIds;
        push (audioQ, timeAt (offset), on, 3, Own, OutRaw, id, track);
        return id;
    }
    void noteOffHeld (int offset, int ch, int note, uint32_t id)
    {
        if (ch < 0 || ch > 15) return;
        const uint8_t off[3] { (uint8_t) (0x80 | ch), (uint8_t) (note & 0x7F), 0 };
        push (audioQ, timeAt (offset), off, 3, Own, OutNoteOff, id);
    }
    // [midifx] the track's own MIDI NOTE data (note1 + chord) for the MIDI FX inputs
    bool trackNoteList (int track, uint8_t* notes, int& k) const { return trackNotes (track, notes, k); }
    int trackChannel (int track) const { return track >= 0 && track < 16 ? cfg.chOut[track].load() : -1; }
    // [integrate] a MIDI step with NOTE dock locks (stock ids 0x80 NOTE, 0x81..0x83 NOTE2..4, 0x86 LENGTH; getters
    // track's own notes play). UNVERIFIED: an unlocked NOTE2..4 keeps the track's interval under a NOTE lock.
    bool stepNotes (int track, const int32_t* lock, int32_t noLock, uint8_t* notes, int& k, int& lengthQ) const
    {
        if (track < 0 || track > 15 || ! trk[track].isMidi.load()) return false;
        if (lock[0] == noLock && lock[1] == noLock && lock[2] == noLock && lock[3] == noLock && lock[6] == noLock) return false;
        const auto& tk = trk[track];
        const int n1 = (lock[0] != noLock ? (int) lock[0] : (int) tk.note1.load()) + tk.transpose.load (std::memory_order_relaxed);   // [stockgaps]
        k = 0;
        if (n1 >= 0 && n1 <= 127) notes[k++] = (uint8_t) n1;
        const int own[3] = { tk.note2.load(), tk.note3.load(), tk.note4.load() };
        for (int j = 1; j < 4 && k > 0; ++j)
            if (const int iv = lock[j] != noLock ? (int) lock[j] : own[j - 1]; iv != 0 && n1 + iv >= 0 && n1 + iv <= 127) notes[k++] = (uint8_t) (n1 + iv);
        lengthQ = lock[6] != noLock ? (lock[6] < 1 ? 1 : lock[6] > 4096 ? 4096 : (int) lock[6]) : (int) tk.lengthQ.load();
        return k > 0;
    }
    // the track's own MIDI NOTE data (note1 + chord, velocity, length) on its OUT channel; velocity < 0 = the track's
    void trackStepAt (int offset, int track, int velocity = -1)
    {
        uint8_t notes[4]; int k = 0;
        if (! trackNotes (track, notes, k)) return;
        noteAt (offset, cfg.chOut[track].load(), notes, k, velocity < 0 ? trk[track].velocity.load() : velocity, trk[track].lengthQ.load(), track);
    }
    // [midiguides] a MIDI track's step fires: its controller locks go out (ACTIVE slots only); a slot locked on an
    // earlier step and not on this one goes back to the track's own value. lock = the step's params by id (kNoLock none).
    // UNVERIFIED (stock): sending locks at the step, the ACTIVE gate and the return to the track value.
    // [midicc34] lanes = the step's lane words as decoded (StepParams::fxLane): CC3 / CC4 locks (nullptr = none)
    void stepLocks (int offset, int track, const int32_t* lock, int32_t noLock, const int32_t* lanes = nullptr)
    {
        if (track < 0 || track > 15 || ! trk[track].isMidi.load()) return;
        // [multitrack] NOTES TO: a routed track's CC / NRPN locks go nowhere in phase 1 (never DIN). PHASE 2 HOOK: send them
        // as CLAP MIDI events on the route's channel to the target plug-in (MIDI-dialect note ports only).
        if (trk[track].routed()) return;
        const int ch = cfg.chOut[track].load();
        if (ch < 0) return;
        for (int j = 0; j < kSlots; ++j)
        {
            const uint32_t w = trk[track].slot[j].load (std::memory_order_relaxed);
            const int32_t l = j < kStockSlots ? lock[slotLockId (j)] : lanes != nullptr ? laneLock (lanes[j - kStockSlots], noLock) : noLock;
            if ((w & 7u) == SlotNone || ! (w & kSlotActive)) { locked[track] &= ~(1u << j); continue; }
            if (l != noLock)
            {
                int v = (int) l + ((w & 7u) == SlotBend ? 8192 : 0);
                if ((w & 7u) != SlotBend && (w & 8u))                            // hi-res: stock units -> the range
                {
                    const uint32_t r = trk[track].range[j].load (std::memory_order_relaxed);
                    v = lockToWire ((int) l, (int) (r & 0x3fffu), (int) (r >> 14 & 0x3fffu));
                }
                lockV[track][j] = v;                                            // [modmidi] the base MOD rows add to
                slotAt (offset, ch, w, withMod (track, j, w, v)); locked[track] |= 1u << j;
            }
            else if (locked[track] >> j & 1u) { slotAt (offset, ch, w, withMod (track, j, w, trk[track].base[j].load (std::memory_order_relaxed))); locked[track] &= ~(1u << j); }
        }
    }
    void slotAt (int offset, int ch, uint32_t w, int v) { slotPush (audioQ, timeAt (offset), ch, w, v); }
    // [xyout] one own CC from the audio thread (XY OUT, midi/XyOutCore.h): heard with this block, DIN / USB as portsFor
    uint32_t ccOut = 0;                                   // [xyout] CCs sent by ccAt (tests)
    void ccAt (int offset, int ch, int cc, int v)
    {
        if (ch < 0 || ch > 15 || cc < 0 || cc > 127) return;
        const uint8_t m[3] { (uint8_t) (0xB0 | ch), (uint8_t) cc, (uint8_t) (v < 0 ? 0 : v > 127 ? 127 : v) };
        push (audioQ, timeAt (offset), m, 3, Own);
        ++ccOut;
    }
    // [midiguides] LFO / ENV on a MIDI track's slots (amt[j] -1..1 of the slot's range, added to the track value): sent
    // when the wire value changes (the engine calls this every 4th block = ~5.8 ms: the rate cap); when the
    // modulation stops, the track value once. ACTIVE slots only.
    // [motionrec] mot[j] >= 0: a motion lane's wire value takes the track value's place (a step lock of the slot wins
    // while it holds; -1 / nullptr = none)
    // [modmidi] the MOD matrix's CC rows join here (mod::Bus::midiAmt). The base is the step lock while one holds the
    // slot (lockV), else the motion lane, else the knob value; base + modulation is clamped to the slot's range (CC
    // 0..127, PITCH BEND 0..16383 centred on 8192). The resting value (modulation 0: source still, row removed, LFO
    // bypassed, track muted, transport stopped for the sequencer sources) goes out once. DIN budget: see modTickBegin.
    void modSlots (int track, const float* amt, const int* mot = nullptr)
    {
        if (track < 0 || track > 15 || ! trk[track].isMidi.load() || trk[track].routed()) return;   // [multitrack] (phase 2: CCs)
        const int ch = cfg.chOut[track].load();
        if (ch < 0) return;
        for (int j = 0; j < kSlots; ++j)
        {
            const uint32_t w = trk[track].slot[j].load (std::memory_order_relaxed);
            const bool live = (w & 7u) != SlotNone && (w & kSlotActive);
            const bool lk = (locked[track] >> j & 1u) != 0;
            const bool mo = mot != nullptr && mot[j] >= 0 && ! lk;
            const bool on = (amt[j] != 0.0f || mo) && live;
            if (! on && ! (modded[track] >> j & 1u)) { lastAmt[track][j] = 0.0f; continue; }
            if (! on && mot != nullptr && mot[j] >= 0) continue;                  // [motionrec] a step lock holds the slot now
            const uint32_t r = trk[track].range[j].load (std::memory_order_relaxed);
            const int lo = (int) (r & 0x3fffu), hi = (int) (r >> 14 & 0x3fffu);
            const int base = mo ? mot[j] : lk ? lockV[track][j] : trk[track].base[j].load (std::memory_order_relaxed);
            int v = base;
            if (on) { const double x = base + (double) amt[j] * (hi - lo); v = (int) (x < lo ? lo : x > hi ? hi : x + 0.5); }
            if (on) { modded[track] |= 1u << j; lastAmt[track][j] = amt[j]; }
            if (on && v + 1 == lastMod[track][j]) continue;
            if (on && lastMod[track][j] > 0 && (w & 8u))                     // hi-res: only steps of range / 128 (DIN load)
            {
                const int d = v + 1 - lastMod[track][j], q = (hi - lo + 1) / 128;
                if ((d < 0 ? -d : d) < (q < 1 ? 1 : q)) continue;
            }
            if (! live) { modded[track] &= ~(1u << j); lastMod[track][j] = 0; lastAmt[track][j] = 0.0f; continue; }   // nothing to send
            if (modBudgetOn)                                                 // [modmidi] the shared DIN budget
            {
                const double cost = slotBytes (w);
                if (modTokens < cost) { ++modDeferred; continue; }           // retried next tick (state unchanged)
                modTokens -= cost;
            }
            lastMod[track][j] = on ? v + 1 : 0;           // value + 1 (0 = none sent yet)
            if (! on) { modded[track] &= ~(1u << j); lastAmt[track][j] = 0.0f; }
            slotAt (0, ch, w, v);
            ++modSent;
        }
    }
    // [eucsq] the euclidean squeeze of a MIDI track moved with this step: slot j's modulation is `amt` from now. Sent at the
    // step, before its lock (stepLocks) and its note, not at the next modSlots tick; no DIN budget (one message a hit).
    void armSlot (int offset, int track, int j, float amt, bool own)      // own: this step's lock follows, alone
    {
        if (track < 0 || track > 15 || j < 0 || j >= kSlots || ! trk[track].isMidi.load() || trk[track].routed()) return;
        const int ch = cfg.chOut[track].load();
        const uint32_t w = trk[track].slot[j].load (std::memory_order_relaxed), bit = 1u << j;
        if (ch < 0 || (w & 7u) == SlotNone || ! (w & kSlotActive)) return;
        if (own)
        {   // (an LFO on the slot keeps moving the lock, as before)
            lastAmt[track][j] = amt; lastMod[track][j] = 0;
            if (amt != 0.0f) modded[track] |= bit; else modded[track] &= ~bit;
            return;
        }
        if (locked[track] & bit) { if (amt != 0.0f) modded[track] |= bit; lastAmt[track][j] = amt; return; }   // stepLocks sends it
        if (amt == 0.0f && ! (modded[track] & bit)) return;
        const uint32_t r = trk[track].range[j].load (std::memory_order_relaxed);
        const int lo = (int) (r & 0x3fffu), hi = (int) (r >> 14 & 0x3fffu), base = trk[track].base[j].load (std::memory_order_relaxed);
        const double x = base + (double) amt * (hi - lo);
        const int v = amt == 0.0f ? base : (int) (x < lo ? lo : x > hi ? hi : x + 0.5);
        if (v + 1 != lastMod[track][j]) { slotAt (offset, ch, w, v); ++modSent; }
        lastAmt[track][j] = amt; lastMod[track][j] = amt != 0.0f ? v + 1 : 0;
        if (amt != 0.0f) modded[track] |= bit; else modded[track] &= ~bit;
    }
    // [eucsq] ... and of its MIDI MIXER knob k (0 VOLUME 1 PAN 2 SEND): the modulation moves by d wire steps
    void armMix (int offset, int track, int k, float d)
    {
        if (track < 0 || track > 15 || k < 0 || k > 2 || d == 0.0f) return;
        mixLastMod[track][k] += d;
        mixSend (track, offset, mixLastMod[track], nullptr, nullptr, true);
    }
    // [modmidi] DIN budget for modSlots (LFO / ENV / MOD rows -> CC slots of every MIDI track together): the engine calls
    // this once per ~5.8 ms tick before the tracks (in a rotating order, so no track starves). kModBytesPerSec = 1000
    // bytes/s = 32 % of DIN (31250 baud = 3125 bytes/s): ~330 CC messages/s in all; a bucket of kModBurst = 9 bytes (3 CCs,
    // 2.9 ms of DIN) so a burst never holds a note or clock byte back by more than ~3 ms. Before the first call (Mac
    // tests driving modSlots directly) there is no budget.
    static constexpr double kModBytesPerSec = 1000.0, kModBurst = 9.0;
    bool modBudgetOn = false;
    double modTokens = kModBurst;
    uint32_t modSent = 0, modDeferred = 0;                // [modmidi] tests / log
    void modTickBegin (double seconds)
    {
        modBudgetOn = true;
        modTokens += seconds * kModBytesPerSec;
        if (modTokens > kModBurst) modTokens = kModBurst;
    }
    static int slotBytes (uint32_t w)
    {
        switch (w & 7u) { case SlotCc7: return 3; case SlotCc14: return 6; case SlotNrpn: return (w & 8u) ? 12 : 9; case SlotBend: return 3; case SlotPressure: return 2; default: return 0; }
    }
    // [modmidi] a step lock (or the return to the knob) on a slot under modulation: the lock + the last modulation
    int withMod (int track, int j, uint32_t w, int v)
    {
        if (! (modded[track] >> j & 1u) || lastAmt[track][j] == 0.0f) return v;
        const uint32_t r = trk[track].range[j].load (std::memory_order_relaxed);
        const int lo = (int) (r & 0x3fffu), hi = (int) (r >> 14 & 0x3fffu);
        const double x = v + (double) lastAmt[track][j] * (hi - lo);
        v = (int) (x < lo ? lo : x > hi ? hi : x + 0.5);
        lastMod[track][j] = v + 1;
        (void) w;
        return v;
    }
    void blockEnd (bool playingNow);
    // [midimixer] MIDI MIXER CCs of a MIDI track (audio thread; the engine calls this every 4th block = ~5.8 ms, the rate
    // cap, as modSlots): each knob whose CC is not OFF and whose value is set goes out when its wire value (the track's
    // value, a step lock in `lock` (-1 none) or + LFO / ENV / AT `mod` in wire units) differs from the last one sent on
    // that channel / CC. A new mixGen (project load) forgets what was sent, so everything set goes out again.
    // mod = LFO / ENV in wire steps, atV / atW = an absolute target and its weight (aftertouch / touch strip) - ModBus.
    void mixTick (int track, const float* mod = nullptr, const float* atV = nullptr, const float* atW = nullptr, const float* mot = nullptr)
    {   // [motionrec] mot[k] >= 0: a motion lane's wire value in the knob's place (a step lock wins)
        for (int k = 0; k < 3; ++k) mixMot[track & 15][k] = mot != nullptr ? mot[k] : -1.0f;
        mixSend (track, 0, mod, atV, atW);
    }
    float mixMot[16][3] { { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 },
                          { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 } };
    // [midimixer] a MIDI track's step fires (audio thread, before its notes): its MIXER locks (lock[k] wire 0..127, -1
    // none; latch bit k = LATCH) go out at the step; a knob without a lock returns to the track's value there (STEP, the
    // stock lock rule), unless a LATCHed lock of it is still on. The mod / AT terms of the last tick stay applied.
    void mixStep (int offset, int track, const int8_t* lock, uint8_t latch)
    {
        if (track < 0 || track > 15) return;
        for (int k = 0; k < 3; ++k)
        {
            if (lock[k] >= 0) { mixHeld[track][k] = lock[k]; mixLatched[track] = (uint8_t) ((mixLatched[track] & ~(1u << k)) | (latch & (1u << k))); }
            else if (! (mixLatched[track] >> k & 1u)) mixHeld[track][k] = -1;
        }
        mixSend (track, offset, mixLastMod[track], nullptr, nullptr, true);
    }
    // [midimixer] transport start / stop, a pattern change (Engine, with the sample tracks' LATCH reset, before the
    // block's steps): every held / LATCHed MIXER lock ends (the track's value goes out at the next tick)
    void mixUnlock () { for (int t = 0; t < 16; ++t) { mixLatched[t] = 0; for (auto& h : mixHeld[t]) h = -1; } }
    int mixHeldNow (int track, int k) const { return mixHeld[track & 15][k < 0 ? 0 : k > 2 ? 2 : k]; }   // tests
    uint32_t mixSent = 0;                                 // [midimixer] CCs sent by mixTick (tests)
    void mixSend (int track, int offset, const float* mod, const float* atV, const float* atW, bool keepAt = false)
    {
        if (track < 0 || track > 15) return;
        auto& tk = trk[track];
        const int ch = cfg.chOut[track].load();
        if (const uint32_t g = tk.mixGen.load (std::memory_order_relaxed); g != mixSeenGen[track]) { mixSeenGen[track] = g; for (auto& l : lastMix[track]) l = 0; }
        if (! tk.isMidi.load (std::memory_order_relaxed) || tk.routed() || ch < 0 || ch > 15) { for (auto& l : lastMix[track]) l = 0; return; }   // [multitrack] routed: no MIXER CCs
        for (int k = 0; k < 3; ++k)
        {
            if (! keepAt) { mixLastMod[track][k] = mod != nullptr ? mod[k] : 0.0f; mixLastAtV[track][k] = atV != nullptr ? atV[k] : 0.0f; mixLastAtW[track][k] = atW != nullptr ? atW[k] : 0.0f; }
            const int cc = tk.mixCc[k].load (std::memory_order_relaxed), base = tk.mixVal[k].load (std::memory_order_relaxed);
            const int l = mixHeld[track][k];
            const float w = mixLastAtW[track][k];
            // a knob never set ("--") and not locked on this step sends nothing, modulated or not (an old project's LFO
            // on MIXER VOLUME of a MIDI track stays silent until the knob is turned)
            const float mo = mixMot[track][k];                                  // [motionrec]
            if (cc < 0 || cc > 127 || (base < 0 && l < 0 && mo < 0.0f)) { lastMix[track][k] = 0; continue; }
            float x = l >= 0 ? (float) l : mo >= 0.0f ? mo : (float) base;
            if (w > 0.0f) x += (w > 1.0f ? 1.0f : w) * (mixLastAtV[track][k] - x);
            x += mixLastMod[track][k];
            int v = (int) std::lround (x);
            v = v < 0 ? 0 : v > 127 ? 127 : v;
            const uint32_t key = ((uint32_t) ch << 16 | (uint32_t) cc << 8 | (uint32_t) v) + 1u;
            if (key == lastMix[track][k]) continue;
            lastMix[track][k] = key;
            const uint8_t m[3] { (uint8_t) (0xB0 | ch), (uint8_t) cc, (uint8_t) v };
            push (audioQ, timeAt (offset), m, 3, Own);
            ++mixSent;
        }
    }
    int mixHeld[16][3] { { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 },
                         { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 } };
    uint8_t mixLatched[16] {};
    float mixLastMod[16][3] {}, mixLastAtV[16][3] {}, mixLastAtW[16][3] {};
    // [midimixer] the track was muted / soloed out: its sounding notes end here (only its own, not another track's on the
    // same channel)
    void trackOffAt (int offset, int track)
    {
        if (track < 0 || track > 15) return;
        OutEvent e {}; e.t = timeAt (offset); e.kind = OutTrackOff; e.origin = Own; e.track = (uint8_t) track; e.seq = aseq++;
        if (! audioQ.push (e)) drops.fetch_add (1);
        notify (e.t);
    }
    // [midimixer] MIDI MIXER meter, written by the sender as notes really go out (after MIDI FX, MUTE, NOTE/CC OUT):
    // bits 0..6 the last note-on's velocity, 7..14 notes sounding now (0..255), 16..31 a note-on counter (a note that
    // starts and ends between two UI frames still shows). Any thread reads.
    uint32_t meterWord (int track) const { return track >= 0 && track < 16 ? meterW[track].load (std::memory_order_relaxed) : 0u; }

    // ---- UI thread ----
    void uiSend (const uint8_t* b, int n) { push (uiQ, 0.0, b, n, Own); }
    // [midiguides] one slot value (CC / 14-bit CC / NRPN group / bend / pressure), sent as one unbroken group
    void uiSlot (int ch, uint32_t w, int v) { slotPush (uiQ, 0.0, ch, w, v); }
    // [testerfix] pad down / up on a MIDI track (PLAY mode). The off ends exactly what the on sent: the (channel, notes)
    // are remembered per track at the press, so NOTE / PITCH / CHORD / CHANNEL changed while the pad is held no longer
    // send the off to another key or channel (tester report: stuck notes). Before, uiNoteOff recomputed both.
    void uiNoteOn (int track, int velocity, const gkey::Shared* gk = nullptr)
    {
        if (track < 0 || track > 15) return;
        if (uiHeld[track].n > 0) uiNoteOff (track);                // pressed again before its release: end the last first
        uint8_t notes[4]; int k = 0; const int ch = cfg.chOut[track].load();
        if (ch < 0 || ! trackNotes (track, notes, k)) return;
        for (int i = 0; i < k; ++i) notes[i] = (uint8_t) gkey::liveMap (gk, track, notes[i]);   // [globalkey] uiHeld keeps them
        auto& h = uiHeld[track];
        h.ch = (int8_t) ch; h.n = (uint8_t) k;
        for (int i = 0; i < k; ++i) { h.notes[i] = notes[i]; const uint8_t m[3] { (uint8_t) (0x90 | ch), notes[i], (uint8_t) velocity }; push (uiQ, 0.0, m, 3, Own, OutRaw, 0, track); }
    }
    bool uiNoteOff (int track)                            // pad up: true = it had notes to end
    {
        if (track < 0 || track > 15 || uiHeld[track].n == 0) return false;
        auto& h = uiHeld[track];
        for (int i = 0; i < h.n; ++i) { const uint8_t m[3] { (uint8_t) (0x80 | h.ch), h.notes[i], 0 }; push (uiQ, 0.0, m, 3, Own, OutRaw, 0, track); }
        h.n = 0;
        return true;
    }
    // [testerfix] a project / scene change: end every held pad's notes (as they went out) and forget them
    void uiReleaseHeld() { for (int t = 0; t < 16; ++t) uiNoteOff (t); }
    struct UiHeld { int8_t ch = -1; uint8_t n = 0; uint8_t notes[4] {}; };
    UiHeld uiHeld[16];                                    // UI thread only
    // [midimixer] a SCALE / DRUM MAP pad note of a MIDI track (vel 0 = off), tagged with its track
    void uiNote (int track, int ch, int note, int vel, bool fromMidiIn = false)
    {
        if (ch < 0 || ch > 15) return;
        const uint8_t m[3] { (uint8_t) ((vel > 0 ? 0x90 : 0x80) | ch), (uint8_t) (note & 0x7f), (uint8_t) (vel & 0x7f) };
        push (uiQ, 0.0, m, 3, Own, OutRaw, fromMidiIn ? kFromMidiIn : 0u, track);   // [quantfx3] a MIDI IN key's copy: not an echo mark
    }
    // [atout] pad pressure as poly pressure on the notes the track really sounds (the sender knows them, see deliver)
    void uiPolyTrack (int track, int ch, int v, int mode)  // mode 0 a value, 1 the rest value, 2 forget
    {
        if (track < 0 || track > 15 || ch < 0 || ch > 15) return;
        const uint8_t m[3] { (uint8_t) (0xA0 | ch), 0, (uint8_t) (v & 0x7f) };
        push (uiQ, 0.0, m, 3, Own, OutPolyTrack, (uint32_t) mode, track);
    }
    void uiPolyKey (int track, int ch, int key, int v, int mode)   // [atpoly] see OutPolyKey
    {
        if (track < 0 || track > 15 || ch < 0 || ch > 15) return;
        const uint8_t m[3] { (uint8_t) (0xA0 | ch), (uint8_t) (key & 0x7f), (uint8_t) (v & 0x7f) };
        push (uiQ, 0.0, m, 3, Own, OutPolyKey, (uint32_t) mode, track);
    }
    // [stopkill] ALL SOUND OFF (STOP while stopped): the panic + ALL NOTES OFF (CC 123) and ALL SOUND OFF (CC 120) on
    // every channel a MIDI track sends on (not routed into a plug-in), on its ports. UI thread.
    void uiSoundOff() { for (auto& h : uiHeld) h.n = 0; OutEvent e {}; e.kind = OutSoundOff; e.origin = Own; uiQ.push (e); notify (0.0); }
    uint32_t soundOffSent = 0;                                     // tests: CC messages sent by the last OutSoundOff
    void uiPanic() { for (auto& h : uiHeld) h.n = 0; OutEvent e {}; e.kind = OutAllNotesOff; e.origin = Own; uiQ.push (e); notify (0.0); }   // [testerfix] + forget held pads
    // [mididetect] UI thread: send one SysEx (F0 .. F7, up to 32 bytes) on port 0 DIN / 1 USB; false = the last one is
    // still waiting. The sender thread sends it (the ALSA handle is only used there).
    bool uiSysex (int port, const uint8_t* b, int n)
    {
        if (n < 3 || n > (int) sizeof sysexBuf || sysexReady.load (std::memory_order_acquire)) return false;
        std::memcpy (sysexBuf, b, (size_t) n); sysexLen = n; sysexPort = port;
        sysexReady.store (true, std::memory_order_release);
        notify (0.0);
        return true;
    }

    // ---- MIDI-in thread ----
    // [opt A4] an input message no MIDI OUT MODE forwards (e.g. every incoming clock without THRU (USB IN)) is not
    // queued: deliver() would drop it by the same portsFor() rule (only own messages have side effects there)
    void thruSend (const uint8_t* b, int n, int fromPort)
    {
        const int origin = fromPort == PortDin ? FromDin : FromUsb;
        if (n < 1 || portsFor (origin, b[0]) == 0) return;
        push (thruQ, 0.0, b, n, origin);
    }
    void thruOwn (const uint8_t* b, int n, int track = 0xff) { push (thruQ, 0.0, b, n, Own, OutRaw, kFromMidiIn, track); }   // e.g. MIDI-in note on a MIDI track ([quantfx3] tagged)

    // ---- sender thread ----
    // Moves queued events into the time-ordered heap and sends all that are due. Returns the time of the next one
    // (or now + 1 s when nothing is waiting).
    double pump (double now, Sink& sink)
    {
        if (sysexReady.load (std::memory_order_acquire))                     // [mididetect] one SysEx from the UI
        {
            sink.send (sysexPort, sysexBuf, sysexLen);
            sysexReady.store (false, std::memory_order_release);
        }
        drain (audioQ); drain (uiQ); drain (thruQ);
        struct Counted final : Sink                       // [midiicons] every message that reaches a port: OUT icon
        {
            Sink& s; std::atomic<uint32_t>& n;
            Counted (Sink& sk, std::atomic<uint32_t>& c) : s (sk), n (c) {}
            void send (int port, const uint8_t* b, int len) override
            {
                if (len > 0 && activityByte (b[0])) n.fetch_add (1, std::memory_order_relaxed);
                s.send (port, b, len);
            }
        } counted { sink, outAct };
        while (heapN > 0 && heap[0].t <= now)
        {
            const OutEvent e = heap[0];
            heapPop();
            deliver (e, counted);
        }
        return heapN > 0 ? heap[0].t : now + 1.0;
    }
    std::atomic<bool> sysexReady { false };                                       // [mididetect]
    uint8_t sysexBuf[32] {}; int sysexLen = 0, sysexPort = 0;
    int waiting() const { return heapN; }

    // [opt A4] Sleep until `until` (monotonic s) or until an event is queued that is due before it (was: a 1 ms poll).
    // Producers (push / uiPanic) wake the sender only while it sleeps past their event's time, at most once per sleep.
    // No lost wake-up: sleeper stores its deadline then checks the queues, a producer stores its event then reads the
    // deadline (both with a full fence), so one of them sees the other; `seen` is read before the deadline is stored.
    // The approach to a due event ends with a short sleep, as with the old poll: a sleep longer than 1.2 ms stops 1 ms
    // early (the caller pumps and sleeps again), so the final wake-up is always from a sub-1.2 ms sleep.
    void sleepUntil (double until)
    {
        if (until - monoNow() > 0.0012) until -= 0.001;
        const uint32_t seen = wakeup.seq.load();
        sleepingUntil.store (until);
        std::atomic_thread_fence (std::memory_order_seq_cst);
        if (audioQ.empty() && uiQ.empty() && thruQ.empty()) { sleeps.fetch_add (1, std::memory_order_relaxed); wakeup.waitUntil (until, seen); }
        sleepingUntil.store (0.0);
    }
    void wakeSender() { wakeup.wake(); }                  // thread exit, port rescan
    long sleepCount() const { return sleeps.load (std::memory_order_relaxed); }            // measurement (Mac test)
    long wakeCount() const { return wakes.load(); }
    uint32_t dropped() const { return drops.load(); }
    uint32_t outActivity() const { return outAct.load (std::memory_order_relaxed); }   // [midiicons] any thread

    // which ports an event goes to (MIDI OUT MODE + PROJECT SETTING (MIDI OUT)); bit 0 DIN, bit 1 USB
    int portsFor (int origin, uint8_t status) const
    {
        const bool rt = status >= 0xF0;
        if (rt)
        {
            const int sw = status == 0xF8 ? 0 : status == 0xF2 ? 3 : (status == 0xFA || status == 0xFB || status == 0xFC) ? 1 : -1;
            if (sw >= 0 && ! cfg.out[sw].load()) return 0;
        }
        else if (origin == Own && ! cfg.out[2].load()) return 0;
        int m = 0;
        const int din = cfg.dinMode.load(), usb = cfg.usbMode.load();
        // DIN: OUT = ours; OUT + MIDI IN / OUT + USB IN = ours merged with that input (its channel messages; its clock
        // and transport are not merged because we send our own, following it when it is the sync source);
        // THRU (MIDI IN) = the kernel echoes DIN in to DIN out, we send nothing; THRU (USB IN) = USB in only.
        // (UNVERIFIED: stock's exact merge/thru rules; ours avoids doubled clocks.)
        if (din == DinOut || din == DinOutPlusMidiIn || din == DinOutPlusUsbIn)
        {
            if (origin == Own) m |= 1;
            else if (! rt && ((din == DinOutPlusMidiIn && origin == FromDin) || (din == DinOutPlusUsbIn && origin == FromUsb))) m |= 1;
        }
        else if (din == DinThruUsbIn && origin == FromUsb) m |= 1;
        if (origin == Own) m |= 2;
        else if (usb == UsbOutPlusMidiIn && origin == FromDin && ! rt) m |= 2;
        return m;
    }

    static constexpr int kQ = 1024;
    SpscRing<OutEvent, kQ> audioQ, uiQ, thruQ;

private:
    Config& cfg;
    TrackOut* trk;
    std::atomic<uint32_t> drops { 0 };
    std::atomic<uint32_t> outAct { 0 };                   // [midiicons] messages sent (clock excluded)
    SenderWake wakeup;                                    // [opt A4]
    std::atomic<double> sleepingUntil { 0.0 };            // sender's deadline while it sleeps, 0 = awake
    std::atomic<long> wakes { 0 };
    std::atomic<long> sleeps { 0 };
    void notify (double t)                                // any producer, after its push: lock-free, at most a syscall
    {
        std::atomic_thread_fence (std::memory_order_seq_cst);
        double u = sleepingUntil.load();
        if (u > 0.0 && t < u && sleepingUntil.compare_exchange_strong (u, 0.0)) { wakes.fetch_add (1, std::memory_order_relaxed); wakeup.wake(); }
    }

    // audio-thread state
    struct Bound { int off, step; };
    static constexpr int kMaxB = 16;
    Bound bounds[kMaxB];
    int nb = 0, blockN = 0, prevN = 0;
    double rate = 44100.0, sps = 5512.5, spt = 918.75, blockT0 = 0.0;
    double nextTick = 0.0;                                // samples from this block's start
    int ticksSinceStep = 0, lastStep = -1;
    double lastBoundOff = -1e9;                           // samples from this block's start (negative = earlier)
    bool running = false;
    uint32_t aseq = 1, noteIds = 0;
    uint32_t locked[16] {};                               // [midiguides] slots sent from a lock (audio thread)
    uint32_t modded[16] {};                               // [midiguides] slots under LFO / ENV now
    int lastMod[16][kSlots] {};                           // [midiguides] last value sent by modSlots + 1, 0 = none
    int lockV[16][kSlots] {};                             // [modmidi] a held step lock's wire value (base for MOD rows)
    float lastAmt[16][kSlots] {};                         // [modmidi] the modulation last applied (step locks add it)
    uint32_t lastMix[16][3] {};                           // [midimixer] last ch / CC / value sent by mixTick + 1, 0 = none
    uint32_t mixSeenGen[16] {};
    void slotPush (SpscRing<OutEvent, kQ>& q, double t, int ch, uint32_t w, int v)
    {
        if (ch < 0 || ch > 15 || (w & 7u) == SlotNone) return;
        const int x = v < 0 ? 0 : v > 16383 ? 16383 : v;
        const uint8_t b[3] { (uint8_t) ((w & 7u) == SlotBend ? 0xE0 | ch : (w & 7u) == SlotPressure ? 0xD0 | ch : 0xB0 | ch), (uint8_t) (x >> 7), (uint8_t) (x & 0x7f) };
        push (q, t, b, 3, Own, OutSlot, w & ~kSlotActive);
    }

    static int juce_max (int a, int b) { return a > b ? a : b; }
    double timeAt (double offset) const { return blockT0 + (blk::outFrames() == 128 ? latencySec : blk::outFrames() / 44100.0 + 0.001) + offset / rate; }   // [lowlat]

    bool trackNotes (int track, uint8_t* notes, int& k) const
    {
        if (track < 0 || track > 15 || ! trk[track].playsNotes()) return false;   // [plugnotes] PLUGIN tracks too
        const int n1 = trk[track].note1.load() + trk[track].transpose.load (std::memory_order_relaxed);   // [stockgaps] TRANSPOSE
        k = 0;
        if (n1 < 0 || n1 > 127) return false;
        notes[0] = (uint8_t) n1; k = 1;
        for (int iv : { (int) trk[track].note2.load(), (int) trk[track].note3.load(), (int) trk[track].note4.load() })
            if (iv != 0 && n1 + iv >= 0 && n1 + iv <= 127) notes[k++] = (uint8_t) (n1 + iv);
        return true;
    }

    void push (SpscRing<OutEvent, kQ>& q, double t, const uint8_t* b, int n, int origin, int kind = OutRaw, uint32_t id = 0, int track = 0xff)
    {
        if (track >= 0 && track < 16 && trk[track].plug.load (std::memory_order_relaxed)) return;   // [plugnotes] a PLUGIN track's
        // [multitrack] a NOTES TO track: nothing goes out but note-offs (notes it sent before its route was set end)
        if (track >= 0 && track < 16 && trk[track].routed() && ! (n >= 1 && ((b[0] & 0xF0) == 0x80 || (n >= 3 && (b[0] & 0xF0) == 0x90 && b[2] == 0)))) return;
        OutEvent e {};                                                                               // notes never go out here
        e.t = t; e.len = (uint8_t) (n > 3 ? 3 : n);
        std::memcpy (e.b, b, e.len);
        e.origin = (uint8_t) origin; e.kind = (uint8_t) kind; e.id = id; e.track = (uint8_t) (track < 0 || track > 15 ? 0xff : track);
        e.seq = &q == &audioQ ? aseq++ : 0;               // only the audio queue needs ordering among equal times
        if (! q.push (e)) drops.fetch_add (1);
        notify (t);                                       // [opt A4]
    }
    void noteOnOff (SpscRing<OutEvent, kQ>& q, double t, int ch, int note, int vel, double tOff, int track = 0xff)
    {
        const uint8_t on[3] { (uint8_t) (0x90 | ch), (uint8_t) (note & 0x7F), (uint8_t) (vel < 1 ? 1 : vel > 127 ? 127 : vel) };
        const uint32_t id = ++noteIds;                    // UI / thru notes use id 0
        push (q, t, on, 3, Own, OutRaw, id, track);
        const uint8_t off[3] { (uint8_t) (0x80 | ch), (uint8_t) (note & 0x7F), 0 };
        push (q, tOff, off, 3, Own, OutNoteOff, id, track);
    }
    void rt (double offset, uint8_t status)
    {
        const uint8_t m[1] { status };
        push (audioQ, timeAt (offset), m, 1, Own);
    }
    void spp (double offset, int sixteenths)
    {
        const uint8_t m[3] { 0xF2, (uint8_t) (sixteenths & 0x7F), (uint8_t) ((sixteenths >> 7) & 0x7F) };
        push (audioQ, timeAt (offset), m, 3, Own);
    }

    // sender state
    static constexpr int kHeap = 2048;
    OutEvent heap[kHeap];
    int heapN = 0;
    uint32_t rseq = 0;
    uint32_t owner[16][128] {};                           // id of the note-on now sounding per channel/note
    uint8_t sounding[NumPorts][16][128] {};
    // [midimixer] meter bookkeeping (sender thread): which track's note sounds per channel / note, notes per track
    uint8_t ownTrk[16][128];
    int heldN[16] {}, lastVel[16] {};
    uint32_t onCount[16] {};
    uint16_t polyLast[16][16] {};                         // [atout] (ch << 8 | note) + 1 of the notes pressured last, per track
    uint8_t polyKey[16][128] {}; bool polySent[16][128] {};   // [atpoly] sender thread: OutPolyKey's state per key
    uint8_t polyVal[16] {};                               // [atout] the track's poly value + 1 while a press holds one (0 none)
    std::atomic<uint32_t> meterW[16] {};
    bool ownInit = false;
    void meterPub (int tr) { meterW[tr].store ((uint32_t) (lastVel[tr] & 0x7f) | (uint32_t) (heldN[tr] > 255 ? 255 : heldN[tr]) << 7 | (onCount[tr] & 0xffffu) << 16, std::memory_order_relaxed); }
    void meterOn (int ch, int note, int tr, int vel)
    {
        ownTrk[ch][note] = (uint8_t) tr;
        if (tr > 15) return;
        ++heldN[tr]; ++onCount[tr]; lastVel[tr] = vel; meterPub (tr);
    }
    void meterOff (int ch, int note)
    {
        const int tr = ownTrk[ch][note];
        ownTrk[ch][note] = 0xff;
        if (tr > 15) return;
        if (heldN[tr] > 0) --heldN[tr];
        meterPub (tr);
    }

    static bool before (const OutEvent& a, const OutEvent& b) { return a.t < b.t || (a.t == b.t && a.seq < b.seq); }
    void heapPush (const OutEvent& e)
    {
        if (heapN >= kHeap) { drops.fetch_add (1); return; }
        int i = heapN++;
        heap[i] = e;
        while (i > 0) { const int p = (i - 1) / 2; if (! before (heap[i], heap[p])) break; std::swap (heap[i], heap[p]); i = p; }
    }
    void heapPop()
    {
        heap[0] = heap[--heapN];
        int i = 0;
        for (;;)
        {
            const int l = 2 * i + 1, r = l + 1;
            int m = i;
            if (l < heapN && before (heap[l], heap[m])) m = l;
            if (r < heapN && before (heap[r], heap[m])) m = r;
            if (m == i) break;
            std::swap (heap[i], heap[m]); i = m;
        }
    }
    void drain (SpscRing<OutEvent, kQ>& q)
    {
        OutEvent e;
        while (q.pop (e))
        {
            if (e.seq == 0) e.seq = ++rseq | 0x80000000u;  // UI / thru: after audio events of the same time
            heapPush (e);
        }
    }
    void allOff (Sink& sink)
    {
        for (int tr = 0; tr < 16; ++tr) { heldN[tr] = 0; meterPub (tr); }    // [midimixer]
        std::memset (ownTrk, 0xff, sizeof ownTrk);
        for (int p = 0; p < NumPorts; ++p)
            for (int c = 0; c < 16; ++c)
                for (int k = 0; k < 128; ++k)
                    if (sounding[p][c][k]) { const uint8_t m[3] { (uint8_t) (0x80 | c), (uint8_t) k, 0 }; sink.send (p, m, 3); sounding[p][c][k] = 0; }
        int w = 0;                                        // drop our queued notes: nothing sounds any more
        for (int i = 0; i < heapN; ++i)
        {
            const auto& e = heap[i];
            const bool ownNote = e.origin == Own && ((e.b[0] & 0xF0) == 0x90 || (e.b[0] & 0xF0) == 0x80);
            if (e.kind != OutNoteOff && ! ownNote) heap[w++] = e;
        }
        heapN = w;
        for (int i = heapN / 2 - 1; i >= 0; --i)           // re-heapify
        {
            int j = i;
            for (;;)
            {
                const int l = 2 * j + 1, r = l + 1; int m = j;
                if (l < heapN && before (heap[l], heap[m])) m = l;
                if (r < heapN && before (heap[r], heap[m])) m = r;
                if (m == j) break;
                std::swap (heap[j], heap[m]); j = m;
            }
        }
    }
    // [midiincc] feedback guard: a CC we put on the wire (value + time per channel / CC; midiin::EchoGuard)
    void markOwn (const uint8_t* m, int len)
    {
        if (len >= 3 && (m[0] & 0xF0) == 0xB0) cfg.echo.mark (m[0] & 0x0F, m[1] & 0x7F, m[2] & 0x7F, monoNow());
    }
    void deliver (const OutEvent& e, Sink& sink)
    {
        if (! ownInit) { std::memset (ownTrk, 0xff, sizeof ownTrk); ownInit = true; }   // [midimixer]
        if (e.kind == OutAllNotesOff) { allOff (sink); return; }
        if (e.kind == OutSoundOff)                        // [stopkill]
        {
            allOff (sink);
            uint32_t chans = 0, sent = 0;
            for (int t = 0; t < 16; ++t)
            {
                const int ch = cfg.chOut[t].load();
                if (trk[t].isMidi.load (std::memory_order_relaxed) && ! trk[t].routed() && ch >= 0 && ch < 16) chans |= 1u << ch;
            }
            for (int ch = 0; ch < 16; ++ch)
            {
                if (! (chans >> ch & 1u)) continue;
                const int ports = portsFor (Own, (uint8_t) (0xB0 | ch));
                const uint8_t a[3] { (uint8_t) (0xB0 | ch), 123, 0 }, b[3] { (uint8_t) (0xB0 | ch), 120, 0 };
                for (int p = 0; p < NumPorts; ++p) if (ports & (1 << p)) { sink.send (p, a, 3); sink.send (p, b, 3); sent += 2; }
                markOwn (a, 3); markOwn (b, 3);
            }
            soundOffSent = sent;
            return;
        }
        if (e.kind == OutTrackOff)                        // [midimixer] that track's sounding notes end
        {
            for (int c = 0; c < 16; ++c)
                for (int k = 0; k < 128; ++k)
                    if (ownTrk[c][k] == e.track)
                    {
                        for (int p = 0; p < NumPorts; ++p)
                            if (sounding[p][c][k]) { const uint8_t m[3] { (uint8_t) (0x80 | c), (uint8_t) k, 0 }; sink.send (p, m, 3); sounding[p][c][k] = 0; }
                        meterOff (c, k);
                    }
            return;
        }
        if (e.kind == OutPolyTrack)                       // [atout] the track's sounding notes (any channel)
        {
            const int ports = portsFor (e.origin, 0xA0), tr = e.track & 15;
            polyVal[tr] = e.id == 0 ? (uint8_t) (e.b[2] + 1) : 0;
            if (e.id == 2) { std::memset (polyLast[tr], 0, sizeof polyLast[tr]); return; }
            int n = 0;
            for (int c = 0; c < 16; ++c)
                for (int k = 0; k < 128; ++k)
                {
                    if (ownTrk[c][k] != e.track || polyKey[tr][k] != 0) continue;   // [atpoly] a pad's own key: its own value
                    bool any = false;
                    for (int p = 0; p < NumPorts; ++p)
                        if ((ports & (1 << p)) && sounding[p][c][k]) { const uint8_t m[3] { (uint8_t) (0xA0 | c), (uint8_t) k, e.b[2] }; sink.send (p, m, 3); any = true; }
                    if (any && n < 16) { if (n == 0) std::memset (polyLast[tr], 0, sizeof polyLast[tr]); polyLast[tr][n++] = (uint16_t) ((c << 8 | k) + 1); }
                }
            if (n == 0)                                   // none sounding (released, an ease running): the notes pressured last
                for (int i = 0; i < 16 && polyLast[tr][i] != 0; ++i)
                {
                    const int w = polyLast[tr][i] - 1;
                    const uint8_t m[3] { (uint8_t) (0xA0 | (w >> 8)), (uint8_t) (w & 0x7f), e.b[2] };
                    for (int p = 0; p < NumPorts; ++p) if (ports & (1 << p)) sink.send (p, m, 3);
                }
            if (e.id == 1) std::memset (polyLast[tr], 0, sizeof polyLast[tr]);   // the rest value ends it
            return;
        }
        if (e.kind == OutPolyKey)                         // [atpoly] one key: 0 none, 255 a pad's, nothing sent yet, else value + 1
        {
            const int ports = portsFor (e.origin, 0xA0), c = e.b[0] & 15, k = e.b[1] & 0x7f;
            uint8_t& st = polyKey[e.track & 15][k];
            if (e.id >= 2) { st = e.id == 3 ? (st == 0 ? 255 : st) : 0; return; }
            bool on = false, was = st != 0 && st != 255 && polySent[e.track & 15][k];
            for (int p = 0; p < NumPorts; ++p) if ((ports & (1 << p)) && sounding[p][c][k] && ownTrk[c][k] == e.track) on = true;
            if (e.id == 0 && was && st == (uint8_t) (e.b[2] + 1)) return;       // no change (two pads on the key)
            if (on || was)                                // sounding, or just ended (the rest value / a RELEASE ease still goes out)
                for (int p = 0; p < NumPorts; ++p) if (ports & (1 << p)) { const uint8_t m[3] { (uint8_t) (0xA0 | c), (uint8_t) k, e.b[2] }; sink.send (p, m, 3); }
            polySent[e.track & 15][k] = e.id == 0 && (on || was);
            st = e.id == 0 ? (uint8_t) (e.b[2] + 1) : 0;
            return;
        }
        if (e.kind == OutSlot)                            // [midiguides] the whole group, back to back on each port
        {
            const int ports = portsFor (e.origin, e.b[0]);
            uint8_t m[4][3]; int len[4];
            const int n = encodeSlot (e.id, e.b[1] << 7 | e.b[2], e.b[0] & 0x0F, m, len);
            for (int p = 0; p < NumPorts; ++p) if (ports & (1 << p)) for (int i = 0; i < n; ++i) sink.send (p, m[i], len[i]);
            if (ports != 0) for (int i = 0; i < n; ++i) markOwn (m[i], len[i]);   // [midiincc]
            return;
        }
        const uint8_t st = e.b[0];
        const int ports = portsFor (e.origin, st);
        const int type = st & 0xF0, ch = st & 0x0F, note = e.b[1] & 0x7F;
        const bool own = e.origin == Own;
        if (own && type == 0x90 && e.len == 3 && e.b[2] > 0)
        {   // a note already sounding is ended first (retrigger); its scheduled note-off then no longer applies
            bool was = false, on = false;
            for (int p = 0; p < NumPorts; ++p)
                if (sounding[p][ch][note]) { const uint8_t m[3] { (uint8_t) (0x80 | ch), (uint8_t) note, 0 }; sink.send (p, m, 3); sounding[p][ch][note] = 0; was = true; }
            if (was) meterOff (ch, note);                 // [midimixer]
            owner[ch][note] = e.id;
            for (int p = 0; p < NumPorts; ++p) if (ports & (1 << p)) { sink.send (p, e.b, e.len); sounding[p][ch][note] = 1; on = true; }
            if (on && e.id != kFromMidiIn) cfg.noteEcho.mark (ch, note, 0, monoNow());   // [quantfx3] our own note (not a MIDI IN key's copy)
            if (on) meterOn (ch, note, e.track, e.b[2]);   // [midimixer]
            if (on && e.track < 16 && polyKey[e.track][note] != 0)   // [atpoly] a pad's own key: its value (none while still in the dead zone)
            {
                if (polyKey[e.track][note] == 255) return;
                const uint8_t m[3] { (uint8_t) (0xA0 | ch), (uint8_t) note, (uint8_t) (polyKey[e.track][note] - 1) };
                for (int p = 0; p < NumPorts; ++p) if (ports & (1 << p)) sink.send (p, m, 3);
                polySent[e.track][note] = true;
                return;
            }
            if (on && e.track < 16 && e.id == 0 && polyVal[e.track] != 0)            // [atpoly] a new SCALE pad's key next to held ones: its own
                for (const uint8_t v : polyKey[e.track]) if (v != 0) return;         // pressure follows (OutPolyKey), not the strongest pad's
            if (on && e.track < 16 && polyVal[e.track] != 0)   // [atout] a press holds a poly value: the new note gets it
            {
                const uint8_t m[3] { (uint8_t) (0xA0 | ch), (uint8_t) note, (uint8_t) (polyVal[e.track] - 1) };
                for (int p = 0; p < NumPorts; ++p) if (ports & (1 << p)) sink.send (p, m, 3);
                uint16_t* l = polyLast[e.track];
                for (int i = 0; i < 16; ++i) if (l[i] == 0 || l[i] == (uint16_t) ((ch << 8 | note) + 1)) { l[i] = (uint16_t) ((ch << 8 | note) + 1); break; }
            }
            return;
        }
        if (own && (type == 0x80 || (type == 0x90 && e.len == 3 && e.b[2] == 0)))
        {   // a scheduled note-off ends only the note-on it was made with
            if (e.kind == OutNoteOff && e.id != owner[ch][note]) return;
            bool was = false;
            for (int p = 0; p < NumPorts; ++p) if (sounding[p][ch][note]) { sink.send (p, e.b, e.len); sounding[p][ch][note] = 0; was = true; }
            if (was) meterOff (ch, note);                 // [midimixer]
            return;
        }
        for (int p = 0; p < NumPorts; ++p) if (ports & (1 << p)) sink.send (p, e.b, e.len);
        if (own && ports != 0) markOwn (e.b, e.len);              // [midiincc]
        if (own && st == 0xFC) allOff (sink);             // our STOP: our MIDI-track notes end (UNVERIFIED stock)
    }

};

// audio-thread clock + transport: 24 clocks a beat (6 per step), locked to the sequencer's steps
inline void OutCore::blockEnd (bool playingNow)
{
    const double n = blockN;
    int i = 0;
    for (; i < nb; ++i)
    {
        const auto& b = bounds[i];
        if (running && b.step == lastStep && b.off - lastBoundOff < 0.5 * sps)
        {   // the same step again (beat lock / Link pulled the position back): realign only, no extra clocks
            nextTick = b.off + spt;
            lastBoundOff = b.off;
            continue;
        }
        lastStep = b.step;
        lastBoundOff = b.off;
        if (! running && playingNow)
        {   // transport started: START from the top, else SONG POSITION + CONTINUE; the next clock is the downbeat
            for (; ticksSinceStep < 6 && nextTick < b.off; ++ticksSinceStep) { rt (nextTick, 0xF8); nextTick += spt; }
            if (b.step <= 0) rt (b.off, 0xFA);
            else { spp (b.off, b.step); rt (b.off, 0xFB); }
            running = true;
        }
        else if (running)
        {   // ticks inside the step just ended (exactly 5 after the step's own), then the step's own
            for (; ticksSinceStep < 5 && nextTick < b.off; ++ticksSinceStep) { rt (nextTick, 0xF8); nextTick += spt; }
            for (; ticksSinceStep < 5; ++ticksSinceStep) rt (b.off, 0xF8);   // tempo jumped up: catch up, keep the count
        }
        rt (b.off, 0xF8);
        ticksSinceStep = 0;
        nextTick = b.off + spt;
    }
    if (running && ! playingNow)
    {
        rt (0, 0xFC);
        running = false;
        lastStep = -1;
    }
    // free-running while stopped (receivers keep our tempo); while running at most 5 between steps
    while (nextTick < n)
    {
        if (running && ticksSinceStep >= 5) { nextTick = n; break; }
        rt (nextTick, 0xF8);
        ++ticksSinceStep;
        if (ticksSinceStep > 1000) ticksSinceStep = 6;
        nextTick += spt;
    }
    nextTick -= n;
    lastBoundOff -= n;
    nb = 0;
}

// Everything the engine reaches: the settings, the outgoing core, the router and the queue of MIDI-in notes for it.
struct Link
{
    Config cfg;
    TrackOut tracks[16];
    OutCore out { cfg, tracks };
    InRouter router { cfg };
    SpscRing<InEvent, 256> toEngine;
    SpscRing<InEvent, 256> toUi;                                // [midiincc] InCc -> MidiInControl (UI thread)
    // [midimixer] MIDI tracks muted / soloed out right now (bit per track; the engine writes it every block): live notes
    // (pads, SCALE pads, MIDI IN) of these tracks start nothing
    std::atomic<uint32_t> silent { 0 };
    xyout::Live xyOut;                                          // [xyout] XY OUT settings (UI writes, the engine reads)
    // [midiicons] MIDI IN icon: every received message (MIDI-in thread), clock / active sensing excluded
    std::atomic<uint32_t> inAct { 0 };
    void countIn (const uint8_t* b, int n) { if (n > 0 && activityByte (b[0])) inAct.fetch_add (1, std::memory_order_relaxed); }
};

// [xyout] XY OUT: the engine's call every 256 frames (audio thread; Engine::xyOutTick), shared with tools/xyout_test.cpp.
// x / y = the pad's glided point (mx::Pad cx / cy), touch = mx::Pad::touch.
inline void xyOutTick (xyout::Sender& tx, double now, float x, float y, bool touch, Link& l)
{
    tx.tick (now, x, y, touch, l.xyOut.word.load (std::memory_order_relaxed), [&l] (int ch, int cc, int v) { l.out.ccAt (0, ch, cc, v); });
}
}
