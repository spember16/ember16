// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [mixout] The analog filter (Dave Smith "DSF" board): its digital controls. HARDWARE ONLY - the emulator has no DAC,
// GPIO or filter loop (the shim answers /dev/dac_spi4.0 silently). Plain C++: tools/mixbus_test.cpp checks the laws.
//
//  - Panel pots (RX frame words, our panel.c pots[0..2]; UIInputManager has exactly three analog objects): pot 0 (byte 38,
//    inverted by panel_rx_frame_convert) = DRIVE, pot 2 (byte 42, inverted) = HP CUTOFF: DaveSmithController ctor
//    Emulator (stock 1.60, 2026-11-30, tools: event main_out value N): it scales PHONES only (wire 1023 = x1.0, 767 -6.7 dB,
//    512 -14.2 dB, 256 -24.5 dB, 20 -40.7 dB) and at exactly 0 it silences MAIN and PHONES. [phonesknob] Ours follows it
//    (src/potfilt.h + mix/OutVol.h: decoded law, filter, ramp; OUT 3-8 too). UNVERIFIED on the unit which panel knob it is
//    (the factory AD TEST page calls this word MASTER). LP CUTOFF and RESONANCE: no field that stock's
//    frame decoder reads (src/panelprobe.h; the raw-frame interceptors and four whole-panel listeners are not decoded:
//    UNVERIFIED), no software path found in stock. The panel probe (empty file sp16_panelprobe on the stick) settles it.
//  - HP CUTOFF: pot (inverted, stock's 5-tap mean with no jitter hold, src/potfilt.h) -> value 0..1023 -> u16 table
//    below) -> written by the panel reader thread after each panel frame, only when it changed: DsfHipassDac::writeData
//    +0x38 k = 1, +0x3c = 3 / 50, +0x40 = exp(ln 32768 / (250 / 3)) = 1.13288; one call per 3 ms panel frame):
//    while the gliding code is <= 71 (pot below ~255 / 1023) and the target is not below it, k = 1 and the code
//    multiplies by 1.13288 per frame (x32768 in 250 ms), capped at the target; otherwise k fades by 0.06 per frame (50 ms)
//    while the output blends from the glide to the target with weight (1 - k)^2, and at k = 0 the output IS the target.
//    So: rising out of the bottom quarter glides (4 -> 3276 in ~41 frames = ~123 ms), every other move (falling, or
//    anything starting above code 71) is immediate. The flag at +0x20 (non-zero = no glide) is 0 from the ctor; its
//    writer was not found (UNVERIFIED, taken as 0). Before [potfeel] ours glided x1.06 per 5 ms UI tick over the WHOLE
//    range, rising (4 -> 3276 in ~575 ms, ~60 ms per doubling mid-range where stock is instant) and read the raw pot with
//    no mean - the user's "slow ramp" on the unit (log 2026-12-02: "HP CUTOFF raw 240 -> 783 (DAC word 4)").
//  - Routing (ProjectData + per-scene RoutingData): bDaveSmithFilter, daveSmithRouteMode DaveSmithRouteMode_Master /
//    _Track, daveSmithSendMode DaveSmithSendMode_PreFx / _PostFx, daveSmithSendTrack 0..15 (DaveSmithManager
//    assignToMaster / assignToTrack(i, SendTrackSource)).
//    on, 4 TRACK off; the line is written (after a fade) only when entering / leaving state 1: state 1 -> the line's
//    Level 1 = the filter in the MAIN analog path (MAIN DAC -> filter -> MAIN jacks) and the loop capture (AK4452 #2)
//    hears the filter's output; level 0 = the filter on the loop (AK4452 #2 out -> filter -> AK4452 #2 in), MAIN direct.
//    Evidence: (a) stock in the emulator, MASTER + ACTIVE: MAIN DAC = master x DRIVE (1.75 at the emulator's mid pot =
//    1 + 3 x 0.5^2, 1.19 at 25 %, x1 at 0), loop playback silent, PHONES = the (silent) loop capture; ACTIVE off: MAIN =
//    master, PHONES = master; TRACK: the track only on the loop playback x DRIVE, MAIN / PHONES = the rest;
//    (b) unit logs 2026-11-29 (ours wrote the levels the other way round): our MASTER (0): return peak = send peak
//    (median +0.06 dB) = the loop; our ACTIVE off (1): send silent, return peak ~1.0 for minutes = the MAIN signal
//    through the filter. Before [dsfprobe] ours wrote 0 for MASTER / TRACK and 1 for off: ACTIVE off put the filter
//    on MAIN with PHONES dry (explains the "filter on MAIN, not on the headphones" report IF ACTIVE was off or the line
//    was never written; with ACTIVE on the old build filtered both), and TRACK filtered all of MAIN. Not explained: two
//    unit windows with line 0, send silent and return ~0.1 (resonance self-oscillation? crosstalk?). Ours writes 0
//    once at start on the unit (a board that powers up at 1 would otherwise keep the filter on MAIN).
//  - [dsfprobe] OURS has two MASTER variants (MixTree dsfMainPathVariant): LOOP (default) keeps line 133 at 0 always and
//    inserts the filter by send / return (master x DRIVE out on the loop playback, the return replaces MAIN, PHONES =
//    MAIN = filtered): what our unit ran on 2026-11-29 (return = send), and hdslave's hardware notes say the same ("keep
//    low for MAIN OUT and the separate filter send / return"; they saw MAIN go silent when toggling it). MAIN PATH =
//    stock's (an empty file sp16_dsf_mainpath on the stick): line 133 = 1 in MASTER + ACTIVE, MAIN DAC x DRIVE, PHONES
//    = the loop capture. One stick session compares both (the 10 s "ANALOG FILTER state:" line).
//  - Loop audio: playback hw:ak4452audio,1 = into the filter (LOOP MASTER + TRACK; stock leaves it silent in MASTER; ours
//    writes it every period, silence while the route is off, so it stays running and primed), capture
//    hw:ak4452audio,1 = the filter's output (both 2 ch). PHONES in MASTER + ACTIVE = that capture (stock); ours falls back
//    to the dry master while the capture is not live (stock would be silent).
//  - [dsffix] unit 2026-11-30 (dsfprobe build, LOOP variant, Live Set Meadow, ACTIVE on, Insert Track Master): the filter
//    never engaged. (1) the route was gated on audio_loop_ok() at push time only (project open / ACTIVE / pot / MIXER
//    edit) - the send stream was down at each of those instants, so "route off/bypass" for the whole session; the route
//    is now the project's (MixTree dsfRoute), the engine falls back to dry while the return is not live. (2) the send
//    stream (loop playback) lost an underrun race every few periods from the first second (src/auxfill.h: 2-period
//    buffer, started by our own write = its period edges on our write instants) and was parked by the watch thread's
//    backoff; now 4 periods + fill control + underruns fixed in place on the audio thread. (3) line 133 polarity: in
//    every window with no send restart and no HP CUTOFF move the return was 0.0003-0.0008 while MAIN played at 1.06-1.15
//    (line 133 = 0): the capture does not hear MAIN at 0 = "0 = MAIN direct" holds (kLine133MainPath = 1). The return's
//    0.07-0.18 windows line up with send-stream restarts and HP CUTOFF / ACTIVE moves (transients into the filter), the
//    0.817626 right after start is identical to 6 digits in both boots with MAIN silent = a start artifact, not audio.
//  - Board line 134 (GPIO5_IO06) LMT_xOFF/ON (see SOFT LIMITER below). Lines are written as /dev/gpiodrv: seek to the
//    line then write ONE byte, never read() (a read turns the line into an input; freesp16 notes).
//    from the line name LMT_xOFF/ON), 10 ms later the input unmuted. Ours: LimitLine below, run by mixtree::tick.
//  - DRIVE: digital gain 1 + 3 (i/1023)^2 (x1 .. x4, +12 dB) on what goes INTO the filter: the MAIN DAC in MASTER, the
//    per block.
#pragma once
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fcntl.h>
#include <unistd.h>
#include "../../../src/plat/plat_dsf.h"          // [plat] the DAC and the board lines (stock: /dev/dac_spi4.0, /dev/gpiodrv)

namespace dsf
{
// [dsffix] board line 133: the level that puts the filter IN the MAIN analog path (the other level = MAIN direct, the
// filter on the loop). ONE place; every write logs which polarity is in use. Evidence for 1 (header): stock's decode
// (polarity constant 0, toNegate in MASTER + ACTIVE writes 1), unit 2026-11-29 (1: return ~1.0 with the send silent =
// MAIN through the filter), unit 2026-11-30 (0 in every window: return 0.0003-0.0008 while MAIN played at 1.06-1.15 in
// the windows with no loop restart and no HP CUTOFF move = the capture does NOT hear MAIN), hdslave's note ("keep low
// for MAIN OUT and the separate filter send / return"). No evidence for the other polarity.
constexpr int kLine133MainPath = 1;
inline unsigned hpDacCode (int v)
{
    v = v < 0 ? 0 : v > 1023 ? 1023 : v;
    const double x = (double) v / 1023.0;
    const long c = std::lround (4.0 + 3272.0 * std::pow (x, 2.8));
    return (unsigned) (c < 4 ? 4 : c > 3276 ? 3276 : c);
}
inline float driveGain (int v)
{
    v = v < 0 ? 0 : v > 1023 ? 1023 : v;
    const float x = (float) v / 1023.0f;
    return 1.0f + 3.0f * x * x;
}
inline void frame (unsigned word, unsigned char* out) { out[0] = (unsigned char) (word & 0xff); out[1] = (unsigned char) (word >> 8 & 0xff); }

// [integrate] stock's limiter line sequence (see the header). UI thread; `write (level)` sets line 134, `mute (bool)` the
// input; tick (ms) = a monotonic millisecond clock. Plain: tools/mixbus_test.cpp drives it with fakes.
struct LimitLine
{
    enum State { Idle, Muting, Writing, Unmuting };
    void set (bool on) { want = on; }
    template <class Write, class Mute>
    void tick (double ms, Write&& write, Mute&& mute)
    {
        if (ms < due) return;
        switch (state)
        {
            case Idle:
                if (! done || want != level) { mute (true); state = Writing; due = ms + 5.0; }   // stock: mute, 5 ms
                else due = ms + 30.0;                                                           // stock: poll 30 ms
                return;
            case Writing: level = want; write (level ? 1 : 0); state = Unmuting; due = ms + 10.0; return;   // 10 ms
            case Unmuting: mute (false); done = true; state = Idle; due = ms + 30.0; return;
            default: return;
        }
    }
    bool want = false, level = false, done = false;
    State state = Idle;
    double due = 0.0;
};

struct HpGlide
{
    static constexpr float kRise = 1.1328839f;      // exp (ln 32768 / (250 / 3))
    static constexpr float kLow = 71.0f;            // +0x28
    static constexpr float kFade = 0.06f;           // 3 / 50
    float cur = 0.0f, k = 1.0f;
    unsigned step (float target)
    {
        if (cur <= kLow && target >= cur) k = 1.0f;                 // gliding up out of the bottom
        else
        {
            k -= kFade;
            if (k <= 0.0f) { k = 0.0f; cur = target; return (unsigned) std::lround (target); }
        }
        cur *= kRise;
        if (cur < 1.0f) cur = 1.0f;
        if (target < cur) cur = target;
        const float w = (1.0f - k) * (1.0f - k);
        return (unsigned) std::lround (cur * (1.0f - w) + target * w);
    }
};

// HP DAC writer, on the panel RX thread ([potfeel]: was the UI tick): the word on change (with stock's glide); the
// select / limiter lines below stay on the UI thread. Opens its devices lazily; a device that does not open is reported
// once and never retried. enabled = false (default) computes only.
class Writer
{
public:
    ~Writer() { if (dac >= 0) plat_dsf_dac_close (dac); if (gpio >= 0) plat_gpio_close (gpio); }
    std::atomic<bool> enabled { false };            // [potfeel] set by the UI thread, read by the RX thread
    unsigned hpWord (int v) const { return hpDacCode (v); }
    // once per panel frame (3 ms, RX thread): HP CUTOFF value 0..1023 (inverted + 5-tap mean, src/potfilt.h); returns
    // true when a word was written. [potfeel] writes off -> on re-sends the current word (the DAC may hold anything).
    bool hpTick (int v)
    {
        const unsigned w = glide.step ((float) hpDacCode (v));
        const bool en = enabled.load (std::memory_order_relaxed);
        const bool resend = en && ! wasEnabled;
        wasEnabled = en;
        if (w == last.load (std::memory_order_relaxed) && ! resend) return false;
        last.store (w, std::memory_order_relaxed);
        if (! en) return false;
        if (dac < 0 && ! dacFailed)
        {
            dac = plat_dsf_dac_open();
            if (dac < 0) { dacFailed = true; std::fprintf (stderr, "[sp16-mod] app: ANALOG FILTER: " PLAT_DSF_DAC_DEV " does not open\n"); }
        }
        if (dac < 0) return false;
        return plat_dsf_dac_write (dac, w) >= 0;      // [plat] stock: the code as u16 LE (= frame() below)
    }
    // [dsfprobe] the board's SEL line (133), as stock: 1 = the filter in the MAIN path (MASTER + ACTIVE only), 0 = the
    // filter on the loop / MAIN direct (TRACK, ACTIVE off). See the header.
    void setMainPath (bool master)
    {
        const int lv = master ? kLine133MainPath : 1 - kLine133MainPath;      // [dsffix] the polarity constant
        if (! enabled || lv == lastIn) return;
        lastIn = lv;
        line (PLAT_GPIO_LINE_DSF_SEL, (unsigned char) lastIn);
        std::fprintf (stderr, "[sp16-mod] app: ANALOG FILTER: board line 133 <- %d (%s; polarity: %d = filter in MAIN path)\n", lastIn,
                      master ? "filter in series with MAIN" : "MAIN direct, filter on the loop", kLine133MainPath);
    }
    int relayLevel() const { return lastIn; }       // -1 = never written
    // [integrate] SOFT LIMITER: line 134 follows bSoftLimitter (stock writes 0 when off), input muted around the write.
    // hw = on the unit (written whatever the analog-loop setting: stock's limiter line is not part of the filter loop)
    template <class Mute>
    void limitTick (double ms, bool on, bool hw, Mute&& mute)
    {
        lim.set (on);
        lim.tick (ms, [&] (unsigned char lv) { if (hw) line (PLAT_GPIO_LINE_LIMITER, lv); }, mute);
    }
    unsigned lastWord() const { return last.load (std::memory_order_relaxed); }
    // [hwpins] clean exit (6.12, Main.cpp shutdown): lines 133 / 134 <- 0 and released now, logged while the app log is
    // still open. Before, only the destructor / atexit released them, after the stick log had closed: the "released" line
    // reached the 6.12 init log but never sp16app.log. No line write reopens them afterwards.
    void releaseLines() { if (gpio >= 0) plat_gpio_close (gpio); gpio = -1; gpioFailed = true; }
private:
    void line (int n, unsigned char level)
    {
        if (gpio < 0 && ! gpioFailed)
        {
            gpio = plat_gpio_open();
            if (gpio < 0) { gpioFailed = true; std::fprintf (stderr, "[sp16-mod] app: ANALOG FILTER: " PLAT_GPIO_DEV " does not open\n"); }
        }
        if (gpio < 0) return;
        if (plat_gpio_write (gpio, n, level) < 0)
            std::fprintf (stderr, "[sp16-mod] app: ANALOG FILTER: gpio line %d write failed\n", n);
    }
    int dac = -1, gpio = -1, lastIn = -1;
    bool dacFailed = false, gpioFailed = false;
    LimitLine lim;                                  // [integrate]
    HpGlide glide;                                  // [potfeel] RX thread only
    bool wasEnabled = false;                        // RX thread only
    std::atomic<unsigned> last { 0xffffffffu };
};
}
