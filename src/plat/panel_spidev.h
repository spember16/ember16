/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [panel612] Front panel MCU (uCOM2, ECSPI1 CS1) from Linux 6.12 userspace through spidev.
 *
 * The cycle is the one Pioneer's subucom_spi driver runs on stock 3.0.101 (GPLv2 source 1.30,
 * arch/arm/mach-mx6/subucom_spi.c + .config, copied to ~/code/third_party/pioneer-gpl-sp16-1.30/linux-3.0.101):
 *  - SPI mode 1 (SUBUCOM_SPI_MODE), 1.5 MHz (board-mx6q_sabresd.c subucom_spi_device[1]), 32-bit words;
 *  - the app sets endian 1 (SUBUCOM_IOC_WR_ENDIAN), so the driver swab32()s every word of TX and RX: with the
 *    controller sending each 32-bit word MSB first, the wire carries the frame in plain byte order (byte 0 first);
 *  - one full-duplex 128-byte transfer per 3 ms timer tick (CONFIG_HZ=1000, SUBUCOM_SPI_TIMER_INTERVAL 3);
 *  - chip select: stock muxes DISP0_DAT15 as the native ECSPI1_SS1 (board-mx6q_sabresd.h:86) and the subucom path
 *    calls spi_imx_transfer() directly (CONFIG_SPI_NOT_USE_WORKQUE: no bitbang GPIO chip select). With SBBCTRL set and
 *    a 32-bit burst length the controller negates SS between bursts, i.e. CS frames every 32-bit word (i.MX6 RM SS_CTL;
 *    from the RM text as remembered, not measured). [panelcs] 6.12 does the same: with ecspi1 on the native SS1 (no
 *    cs-gpios, kernel branch tmp/panel-native-ss) spi-imx offers SPI_CS_WORD, and a frame with SPI_CS_WORD set (spidev
 *    patch 0009) is ONE 128-byte transfer with SS framed per word in hardware (PS_CS_HW, the default). The old path
 *    (PS_CS_SPLIT: 32 four-byte transfers with cs_change, one IRQ + wake-up each) and PS_CS_FRAME (held) stay for A/B;
 *  - CONFIG_SPI_RETRY_TRANSFER: a tick only transfers when XREADY2 (GPIO5_IO31, the panel MCU's ready line, an input)
 *    has toggled since the last transfer; otherwise it re-reads every 100 us, at most 11 times, then skips the tick.
 *    The tool's default is PS_XREADY_OFF (a transfer every tick). [panelfix] "never toggles" held only with zero
 *    transfers: the MCU toggles the line once per exchange it answers (unit 2026-12-18), so EMBER16's 6.12 backend
 *    now runs the primed gate with a kick (ps_gate_t), plus a minimum idle gap after every exchange (ps_sched_t).
 *
 * Frames (src/panel.c, the protocol EMBER16 runs on stock): RX byte 0 = 0x01, TX byte 0 = 0x02, CRC-16/X-25 over
 * bytes 0..123 stored little-endian at 124/125, TX 0x77 = 0xAA, TX 0x6e = dimmer 1..4, LED bytes 0..74.
 * TX 0x67 bit 0 = standby (the MCU CUTS THE POWER): this module can never set it. TX 0x66 bit 0 = HARD MUTE.
 *
 * Split: panel_spidev_core.c is pure (frame build / parse / CRC / clamps / word swap / XREADY gate / events) and is
 * unit-tested on the Mac; panel_spidev.c is the Linux I/O (spidev + gpio-cdev). */
#ifndef PANEL_SPIDEV_H
#define PANEL_SPIDEV_H
#include <stddef.h>
#include <stdint.h>

#define PS_FRAME 128
#define PS_CRC_LEN 124                 /* CRC covers bytes 0..123 */
#define PS_LED_MAX 74                  /* stock full level per LED byte */
#define PS_RGB_CHANNELS 32             /* 0..15 step keys, 16..31 pads */
#define PS_MONO_CHANNELS 35
#define PS_BUTTONS 38
#define PS_ENCODERS 7                  /* selector + 6 knobs */

/* TX bytes */
#define PS_TX_HDR 0x00
#define PS_TX_HARDMUTE 0x66            /* bit 0 */
#define PS_TX_STANDBY 0x67             /* bit 0 = power cut: always cleared by ps_tx_finalize */
#define PS_TX_DIMMER 0x6e
#define PS_TX_SYNC 0x77

/* ---------------- CRC / word order ---------------- */
uint16_t ps_crc16_x25(const uint8_t *b, size_t n);
/* reverse the bytes of every 4-byte group (n multiple of 4): frame order <-> the buffer handed to a 32-bit-word
 * SPI controller on a little-endian CPU (stock: swab32 per word with endian 1) */
void ps_swab32_buf(uint8_t *dst, const uint8_t *src, size_t n);

/* ---------------- TX ---------------- */
typedef struct {
    uint8_t rgb[PS_RGB_CHANNELS][3];   /* clamped to 0..74 on build */
    uint8_t mono[PS_MONO_CHANNELS];    /* 0 off, 1 dim, 2 full */
    uint8_t dimmer;                    /* 1..4 (1 = dimmest), TX 0x6e */
    uint8_t hard_mute;                 /* TX 0x66 bit 0 */
} ps_leds_t;

void ps_leds_init(ps_leds_t *l, int dimmer, int hard_mute);   /* all off */
void ps_leds_set_rgb(ps_leds_t *l, int ch, int r, int g, int b);
void ps_leds_set_mono(ps_leds_t *l, int ch, int level);
/* a whole frame from scratch (every other byte 0), finalized */
void ps_tx_build(const ps_leds_t *l, uint8_t f[PS_FRAME]);
/* the single gate every valid frame passes: header 0x02, LED bytes <= 74, dimmer 1..4, 0x67 bit 0 cleared,
 * sync 0xAA, CRC */
void ps_tx_finalize(uint8_t f[PS_FRAME]);
/* last check right before a frame goes out: 0 = may be sent. An all-zero frame is allowed (that is what the stock
 * driver clocks out before the app's first frame). Anything else must be a finalized frame. */
int ps_tx_check(const uint8_t f[PS_FRAME]);
/* [ember16-612] as ps_tx_check, but with armed != 0 a frame whose only extra is 0x67 == 0x01 (standby: the MCU cuts the
 * power) passes too. Only the app's armed standby path uses it (ps_arm_standby); the test tool never arms. */
#define PS_STANDBY_MAGIC 0x53544259u   /* "STBY", the same confirmation word as src/panel.c */
int ps_tx_check_armed(const uint8_t f[PS_FRAME], int armed);
const char *ps_tx_check_str(int code);

/* [panelfix] EMBER16-like TX content for the tool's --pattern (pure, Mac-tested). Every frame is built with the channel
 * setters + ps_tx_build, so it always passes ps_tx_check (0x67 = 0, never armed). step = the pattern's step counter.
 *  ember  : a 16-step playhead (white) over lit steps, 8 coloured pads with a flash on hits, mono lamps on / dim with
 *           the dim flags changing every beat (what the app's sequencer pages send);
 *  walk   : one pad lit, moving each step;  blink: every RGB + mono lamp at `level` on even steps, all off on odd;
 *  random : every RGB byte 0..level and every mono lamp off / dim / full, new each step;
 *  mono   : only the mono lamps and their dim flags change (RGB off). */
enum { PS_PAT_NONE = 0, PS_PAT_EMBER, PS_PAT_WALK, PS_PAT_BLINK, PS_PAT_RANDOM, PS_PAT_MONO, PS_PAT_COUNT };
int ps_pattern_id(const char *name);   /* -1 = unknown */
const char *ps_pattern_name(int id);
void ps_pattern_frame(int pat, long step, int dimmer, int hard_mute, int level, uint8_t f[PS_FRAME]);

/* ---------------- RX ---------------- */
enum { PS_RX_OK = 0, PS_RX_ZERO, PS_RX_ALL_FF, PS_RX_BAD_HDR, PS_RX_BAD_CRC };
int ps_rx_check(const uint8_t f[PS_FRAME]);
const char *ps_rx_check_str(int code);
/* for a frame that fails: does it look like a wrong word order, a frame offset or a bit shift (wrong SPI mode)?
 * Writes one line to out; returns 1 when a known pattern fits. */
int ps_rx_diagnose(const uint8_t f[PS_FRAME], char *out, size_t len);

typedef struct {
    uint8_t raw_btn[5];                /* RX bytes 1..5 as read */
    uint8_t buttons[PS_BUTTONS];       /* 1 = pressed (power key: active low, inverted here) */
    uint16_t pad_pressure[16], pad_contact[16];
    uint16_t pots[3];                  /* RX 38/40/42 */
    uint16_t touch_x, touch_y;         /* RX 0x2c / 0x2e: RAW 10-bit resistive ADC (BE16, 0..1023), NOT screen
                                        * coordinates and no pen flag: idle reads ~4,3 (stock and 6.12 alike). Raw X
                                        * runs right to left (high = left), raw Y top to bottom. ps_touch_feed decides. */
    int16_t enc[PS_ENCODERS];          /* RX 48.. int16 counters */
} ps_rx_t;
void ps_rx_decode(const uint8_t f[PS_FRAME], ps_rx_t *r);
const char *ps_button_name(int id);
int ps_button_id(const char *name);

/* ---------------- touch screen (stock pipeline, juce/app/TouchCal.h tcal::*) ---------------- */
/* Calibration: 4 raw readings at the 4 targets (screen 40,29 / 760,29 / 40,434 / 760,434: top-left, top-right,
 * bottom-left, bottom-right), stock's files /root/data/touchcalibration.xml + userTouchCalibration.xml
 * (<TouchCalibrationData CALIB_VALUE_TOUCH_X0..3 / _Y0..3 />), EMBER16's sp16app_touchcal.xml (same format). */
typedef struct {
    int raw[4][2];                     /* [point][0 = x, 1 = y] */
    int target[4][2];
    const char *from;                  /* "built-in unit values" or "file" */
} ps_tcal_t;
void ps_tcal_default(ps_tcal_t *c);    /* the unit's own user calibration (TouchCal.h loadBest fallback) */
int ps_tcal_usable(const int raw[4][2]);   /* stock's corner rule + EMBER16's [calcheck] rectangle rule: 1 = usable */
/* parse the XML text; 0 = loaded into c (only when every value is 0..1023 and the set is usable), < 0 = left as is */
int ps_tcal_parse_xml(ps_tcal_t *c, const char *text);
void ps_tcal_map(const ps_tcal_t *c, int rx, int ry, int *x, int *y);   /* raw -> screen, clamped 0..799 / 0..479 */
int ps_tcal_in_box(const ps_tcal_t *c, int rx, int ry);   /* inside the calibrated box widened by 22 screen px */
int ps_touch_plausible(int rx, int ry);   /* raw 10..1000 on both axes (idle ~4,3 never is) */

/* Raw frames -> down / move / up (tcal::Filter): DOWN after 4 frames in a row in the box and within 16 raw of the
 * frame before (12 ms at 3 ms); while held every in-box frame is a move, one jump > 48 raw is skipped, UP after 2
 * frames in a row without contact. Feed only frames that passed ps_rx_check (all-00 frames carry no touch data). */
enum { PS_TOUCH_NONE = 0, PS_TOUCH_DOWN, PS_TOUCH_MOVE, PS_TOUCH_UP };
typedef struct {
    unsigned history;
    int last_x, last_y, good_x, good_y, outside, touching, skipped;
    int at_x, at_y;                    /* screen position of the last DOWN / MOVE */
} ps_touch_t;
void ps_touch_init(ps_touch_t *t);
int ps_touch_feed(ps_touch_t *t, const ps_tcal_t *c, int rx, int ry);

/* ---------------- input events ---------------- */
enum { PS_EV_BTN = 1, PS_EV_PAD, PS_EV_ENC, PS_EV_TOUCH, PS_EV_POT };
typedef struct {
    int type, id;
    int down;                          /* BTN / PAD / TOUCH: 1 press, 0 release; TOUCH 2 = move */
    int value;                         /* PAD: velocity 1..127 on press; ENC: delta; TOUCH: x; POT: value */
    int value2;                        /* TOUCH: y; PAD: raw 0..1023 value */
    int raw_x, raw_y;                  /* TOUCH: the raw reading behind it */
} ps_event_t;

typedef struct {
    ps_rx_t prev;
    int have;
    void *pads;                        /* padsense state (opaque here; padsense.h) */
    ps_tcal_t tcal;                    /* ps_tcal_default at init; replace with ps_tcal_parse_xml */
    ps_touch_t touch;
    int pot_rep[3];                    /* last reported pot values (events on a move >= 8, against jitter) */
} ps_input_t;
void ps_input_init(ps_input_t *in);
void ps_input_free(ps_input_t *in);
/* one decoded frame -> events (at most max); returns the count */
int ps_input_frame(ps_input_t *in, const ps_rx_t *r, ps_event_t *ev, int max);
int ps_event_str(const ps_event_t *e, char *out, size_t len);

/* ---------------- XREADY gate (stock CONFIG_SPI_RETRY_TRANSFER) ---------------- */
typedef struct {
    int last;                          /* level at the last transfer; starts at 1 as stock (xready_toggle_buff = true) */
    long ticks, xfers, skips, retries;
    /* [panelfix] kick: stock waits for a toggle forever. The MCU toggles XREADY2 once per exchange it ANSWERS (unit
     * 2026-12-18 soak: 1666 toggles / 1667 transfers when clean; 730 / 1667 in a run with all-00 blocks), so one lost
     * exchange would stall a pure gate for good. kick_after > 0: the kick_after-th tick in a row without a toggle
     * transfers anyway (after its 1.1 ms of reads; counted in kicks and xfers) and takes the level read then as the new
     * "last": with 3, one exchange every 3rd tick while the line is silent (~111/s). 0 = stock (never kick). */
    int kick_after, skip_run;
    long kicks;
} ps_gate_t;
void ps_gate_init(ps_gate_t *g);
void ps_gate_prime(ps_gate_t *g, int level);   /* the next read of `level` counts as a toggle */
/* read_level returns 0/1 (or < 0 = error), delay_us sleeps. Returns 1 = transfer now (toggled), 2 = transfer now
 * (kick, no toggle), 0 = skip this tick, -1 error. */
int ps_gate_tick(ps_gate_t *g, int (*read_level)(void *), void (*delay_us)(void *, int), void *ctx);
/* [panelfix] is the line dead (not wired / not driven on this boot)? 1 = at least 200 gated ticks, at most the one
 * primed transfer came from a toggle, and >= 20 kicked exchanges got a GOOD frame back (the MCU answers, the line never
 * moves). A silent MCU (in a block: kicks get all-00) never counts as a dead line. */
int ps_gate_dead(const ps_gate_t *g, long kick_good);

/* ---------------- tick scheduler (pure) ---------------- */
/* [panelfix] When the next exchange may start. min_gap_ns == 0: the old rule exactly (a fixed 3 ms grid; a tick late
 * by less than a period is NOT re-based, so the next exchange starts as soon as the late one ends: back to back).
 * min_gap_ns > 0: additionally never start sooner than min_gap after the end of the previous exchange (the grid is
 * re-based there, counted in slips). Stock never clocked back to back: its timer is re-armed 3 jiffies after each wake
 * and a transfer starts only after XREADY2 toggled (stock frame ~0.7 ms, so >= ~2 ms idle between frames). */
typedef struct {
    long long next_ns, last_end_ns, period_ns, min_gap_ns;
    long slips, resyncs;
} ps_sched_t;
void ps_sched_init(ps_sched_t *s, int period_us, int min_gap_us);
long long ps_sched_start(ps_sched_t *s, long long now_ns);   /* the absolute time the next exchange may start */
void ps_sched_done(ps_sched_t *s, long long end_ns);         /* the exchange ended at end_ns */

/* ---------------- per-tick record ring (pure) ---------------- */
/* [panelfix] the last PS_RING ticks (lateness, idle gap since the previous exchange, exchange time, gate wait, RX kind,
 * TX changed): dumped when a block starts, so a unit log shows what the host did right before it. */
#define PS_RING 32
typedef struct {
    int late_us, gap_us, xfer_us, wait_us; /* gap_us -1 = no previous exchange */
    signed char kind;                  /* PS_RX_* of the frame received, -1 = tick skipped */
    unsigned char tx_changed, kicked;
} ps_tickrec_t;
typedef struct { ps_tickrec_t r[PS_RING]; long n; } ps_ring_t;
void ps_ring_add(ps_ring_t *g, const ps_tickrec_t *t);
/* the last `last` records (<= PS_RING), oldest first, as one line: "late/gap/xfer ms kind" per tick, '*' = TX changed;
 * then the smallest gap and the TX changes among them */
int ps_ring_str(const ps_ring_t *g, int last, char *out, size_t len);

/* ---------------- chip select modes ---------------- */
/* [panelcs] how a frame goes out. HW: one 128-byte transfer with SPI_CS_WORD: on a native chip select the controller
 * frames every 32-bit word (stock's SBBCTRL + 32-bit burst); with a GPIO chip select the SPI core splits it into 32
 * one-word transfers with cs_change (same wire as SPLIT, one ioctl). A kernel whose spidev refuses SPI_CS_WORD falls
 * back to SPLIT at open. SPLIT: 32 transfers of 4 bytes with cs_change in one SPI_IOC_MESSAGE (the 2026-12-17/18 path).
 * FRAME: one transfer, no SPI_CS_WORD: a GPIO CS is held for the whole frame; on a native CS spi-imx holds SS for one
 * long burst in PIO, but its DMA path (>= 64 bytes, use_dma=1) runs 32-bit bursts = SS per word anyway. */
enum { PS_CS_FRAME = 0, PS_CS_SPLIT = 1, PS_CS_HW = 2 };
int ps_cs_mode_id(const char *name);   /* "hw", "split" (alias "word", the old name), "frame"; -1 = unknown */
const char *ps_cs_mode_name(int mode);

/* ---------------- load figures (pure parsers, for the unit A/B) ---------------- */
/* [panelcs] /proc/interrupts: the sum over all CPUs of every line whose text contains `match` (e.g. "2008000.spi",
 * "20ec000.dma-controller", the SDMA); per_cpu (may be NULL, up to max_cpu entries) gets the per-CPU sums. -1 = no line matched. */
long long ps_irq_count(const char *proc_interrupts, const char *match, long long *per_cpu, int max_cpu);
/* /proc/[pid]/stat or /proc/[pid]/task/[tid]/stat: utime + stime in clock ticks; -1 = unparsable */
long long ps_stat_cpu_ticks(const char *stat_text);
/* /proc/stat: the "cpuN" line (cpu < 0: the "cpu" total line) as user nice system idle iowait irq softirq steal
 * (v[0..7]); 0 = found */
int ps_proc_stat_cpu(const char *proc_stat, int cpu, long long v[8]);

/* ---------------- device path rule (pure part) ---------------- */
/* only /dev/spidevB.1 (chip select 1 = the panel); CS0 = the updater MCU and is never opened. 0 = allowed. */
int ps_path_allowed(const char *path, char *why, size_t len);

/* ---------------- link: one tick of the exchange (pure) ---------------- */
/* [panelstab] The per-tick logic shared by EMBER16's mainline backend, the panel612 tool and the Mac fake-MCU test
 * (tools/panel612_test.c): one function, not three copies.
 *  - TX: a mailbox (ps_txbox_t) holds the newest COMPLETE frame that passed the safety check. It starts as a valid
 *    all-off frame with HARD MUTE set, so the very first transfer is a valid frame (never 128 x 0x00). A refused
 *    frame leaves the previous one in place. The caller locks around offer / snapshot (one writer, one reader).
 *  - RX: only a frame with header 0x01 and a good CRC reaches the decoder. All-00 / all-FF / bad header / bad CRC
 *    frames are counted by kind and dropped: input state stays as the last good frame left it.
 *  - Blocks: a run of >= PS_BLOCK_MIN invalid frames is a "block" (the unit, 2026-12-17: the MCU sends all-00 for
 *    1.01 s x n on its own ~1 s grid); its start and end are reported once each (ps_link_note_t) for the log.
 * LEDs depend only on TX: nothing on the RX side ever touches the mailbox. */
#define PS_BLOCK_MIN 8                 /* invalid frames in a row (24 ms) before a run is reported as a block */
typedef struct {
    uint8_t f[PS_FRAME];               /* what goes out every tick */
    int armed;                         /* [ember16-612] standby armed: 0x67 = 1 may pass (ps_tx_check_armed) */
    int allow_zero;                    /* 1 = an all-zero frame may be offered (the tool's --tx zero A/B only) */
    long accepted, refused;
    int last_refusal;                  /* ps_tx_check code of the last refused frame, -1 = all-zero */
} ps_txbox_t;
void ps_txbox_init(ps_txbox_t *b, int dimmer, int hard_mute);   /* valid all-off frame (+ hard mute) */
/* offer the newest complete frame: 0 = it goes out from the next tick on; else the ps_tx_check code (-1 = all-zero
 * refused) and the previous frame stays */
int ps_txbox_offer(ps_txbox_t *b, const uint8_t f[PS_FRAME]);

/* the wire part of one tick: 1 = rx filled, 0 = tick skipped (XREADY gate), < 0 = error (panel_spidev.c: ps_cycle) */
typedef int (*ps_xfer_fn)(void *ctx, const uint8_t tx[PS_FRAME], uint8_t rx[PS_FRAME]);

typedef struct {
    long ticks, xfers, skipped, errors, refused;
    long ok, zero, ff, hdr, crc;       /* RX by kind (ps_rx_check) */
    long glitches;                     /* invalid runs shorter than PS_BLOCK_MIN */
    long blocks, block_frames;         /* runs >= PS_BLOCK_MIN (ended), frames in them */
    long long block_ns_max, block_ns_sum;
    long run, run_zero;                /* the current invalid run: length, all-00 frames in it */
    int run_kind;                      /* PS_RX_* of its first frame */
    long long run_start_ns;
    int have_good;
    uint8_t last_good[PS_FRAME];
    int last_kind;                     /* PS_RX_* of the last exchanged frame, -1 = none */
    uint8_t last_rx[PS_FRAME];         /* the last exchanged frame as received, valid or not (the tool's dumps) */
} ps_link_t;
typedef struct {
    int started;                       /* a run just reached PS_BLOCK_MIN: a block began at start_ns */
    int ended;                         /* a block just ended (a good frame arrived) */
    long long start_ns, len_ns;
    long frames, zero;
    int kind;                          /* PS_RX_* of the block's first frame */
} ps_link_note_t;
void ps_link_init(ps_link_t *L);
/* one tick: exchange tx (the caller's snapshot of the mailbox; checked again here: ps_tx_check_armed, an all-zero
 * frame only with allow_zero), classify the RX. Returns 1 = rx_out holds a VALID frame (decode it), 0 = nothing for
 * the decoder (skipped tick or invalid frame; rx_out untouched), < 0 = error (fn's code; -3 = tx refused, nothing
 * sent). note (may be NULL) reports block start / end. */
int ps_link_step(ps_link_t *L, const uint8_t tx[PS_FRAME], int armed, int allow_zero, ps_xfer_fn fn, void *ctx,
                 long long now_ns, uint8_t rx_out[PS_FRAME], ps_link_note_t *note);
int ps_link_str(const ps_link_t *L, char *out, size_t len);   /* one summary line */

/* ---------------- tick timing (pure) ---------------- */
/* [panelstab] how long each spidev exchange took and how late each tick woke: 100 us buckets up to 20 ms */
#define PS_TIME_BUCKETS 200
typedef struct { long n, over; long long max_ns, sum_ns, min_ns; long hist[PS_TIME_BUCKETS]; } ps_timing_t;   /* min_ns valid when n > 0 */
void ps_timing_add(ps_timing_t *t, long long ns);
long long ps_timing_pct(const ps_timing_t *t, int pct);       /* upper edge of the bucket holding the pct-th % */

/* ---------------- Linux I/O (panel_spidev.c) ---------------- */
#define PS_XREADY_TOGGLE 1             /* stock gate (never toggles after kexec on the unit) */
#define PS_XREADY_OFF 0                /* transfer every tick, no GPIO read (default: proven on the unit 2026-12-17) */
#define PS_XREADY_PRIME 2              /* as TOGGLE, but the first tick transfers (last = !level at open) */
#define PS_XREADY_OBSERVE 3            /* [panelstab] as OFF (a transfer every tick), but XREADY2 is READ (input only)
                                        * right before and right after each transfer and its toggles counted: does the
                                        * MCU toggle it in answer to our transfers? ("never toggles" was only measured
                                        * with 0 transfers: the stock gate starts at last = 1 and the line rests at 1) */
typedef struct {
    const char *dev;                   /* default /dev/spidev0.1 */
    int mode;                          /* default 1 */
    int bpw;                           /* 32 (stock, swapped) or 8 (plain) */
    int swap;                          /* -1 auto (bpw 32 -> swap), 0, 1 */
    uint32_t speed_hz;                 /* default 1500000 */
    int xready;                        /* PS_XREADY_* */
    int period_us;                     /* default 3000 */
    int skip_of_check;                 /* 1 = do not require of_node name "subucom" (still CS1 only) */
    int cs_mode;                       /* [panelcs] PS_CS_HW (default), PS_CS_SPLIT (the old path), PS_CS_FRAME */
    int min_gap_us;                    /* [panelfix] idle time after an exchange before the next may start (ps_sched_t);
                                        * 0 = the old fixed grid (back to back after a late tick). Default PS_MIN_GAP_US */
    int kick_after;                    /* [panelfix] gated modes: transfer anyway after this many given-up ticks in a row
                                        * (ps_gate_t); 0 = stock (never). Default PS_KICK_AFTER */
    int inject_every;                  /* [panelfix] TOOL ONLY (timing A/B): every Nth tick ... */
    int inject_late_us;                /*   ... wake this much later (a late tick: spin after the sleep), or */
    int inject_gap_us;                 /*   ... start exactly this long after the previous exchange ended (> 0), or */
    int inject_stretch_us;             /*   ... pause this long between word 16 and 17 (a stretched exchange) */
} ps_cfg_t;
#define PS_MIN_GAP_US 1000
#define PS_KICK_AFTER 3
void ps_cfg_default(ps_cfg_t *c);

typedef struct {
    int fd, gpio_fd;
    ps_cfg_t cfg;
    int swap;
    ps_gate_t gate;
    ps_sched_t sched;                  /* [panelfix] replaces the bare next_ns grid */
    long long next_ns;                 /* = sched.next_ns after each tick (kept for readers) */
    long xfer_errors, overruns;
    int sent_valid;                    /* a valid (finalized) frame has gone out */
    int standby_armed;                 /* [ember16-612] ps_arm_standby: frames with 0x67 = 1 may go out */
    ps_timing_t xfer_t, late_t;        /* [panelstab] spidev ioctl duration; wake-up lateness of each tick */
    ps_timing_t gap_t;                 /* [panelfix] idle time between the end of one exchange and the start of the next */
    ps_ring_t ring;                    /* [panelfix] the last ticks, for the block-start dump */
    long tx_changes, injected;         /* [panelfix] TX frames that differed from the one before; injected timing faults */
    long kick_good;                    /* [panelfix] kicked exchanges that got a good frame back (ps_gate_dead) */
    uint8_t prev_tx[PS_FRAME];
    int have_prev_tx;
    long xr_reads, xr_toggles, xr_ones, xr_toggles_in_xfer;   /* [panelstab] OBSERVE: reads, level changes, reads at 1,
                                                               * changes seen between before / after one transfer */
    int xr_last, xr_before, xr_after;  /* last level (-1 = none yet), levels around the last transfer */
    char gpio_desc[96];
    int cs_eff;                        /* [panelcs] the mode in use: PS_CS_HW falls back to PS_CS_SPLIT when the kernel
                                        * refuses SPI_CS_WORD */
    int cs_native;                     /* 1 = the controller has no cs-gpios (native SS), 0 = GPIO CS, -1 = unknown */
    char cs_desc[160];
    uint8_t wire_tx[PS_FRAME], wire_rx[PS_FRAME];
} ps_dev_t;

int ps_open(ps_dev_t *d, const ps_cfg_t *cfg, char *err, size_t len);
int ps_info_line(ps_dev_t *d, char *out, size_t len);
/* wait for the next tick, run the XREADY gate, exchange one frame. tx is checked with ps_tx_check first.
 * Returns 1 = rx filled, 0 = tick skipped (no toggle), < 0 = error. */
int ps_cycle(ps_dev_t *d, const uint8_t tx[PS_FRAME], uint8_t rx[PS_FRAME]);
int ps_read_xready(ps_dev_t *d);       /* 0/1, -1 = no line */
/* [ember16-612] allow the standby bit from now on (magic must be PS_STANDBY_MAGIC; 0 = armed). Never undone. */
int ps_arm_standby(ps_dev_t *d, unsigned magic);
/* all LEDs off (+ sync, CRC) for n ticks if a valid frame was ever sent, then close. hard_mute is kept as given. */
void ps_close(ps_dev_t *d, int hard_mute);

#endif
