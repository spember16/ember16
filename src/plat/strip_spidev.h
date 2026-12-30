/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [strip612] Touch strip (AD7147 capacitance-to-digital converter, ECSPI3 CS0) from Linux 6.12 userspace via spidev.
 *
 * The AD7147 does NOT compute a slider position. On stock 3.0.101 Pioneer's kernel driver does: cdc_spi.c (GPLv2 1.30,
 * arch/arm/mach-mx6/cdc_spi.c + rmx_cdc.h, CONFIG_CDC_SPI_REDUCE_TIME=y, CONFIG_CDC_SPI_READ_OPTIMIZE=y) configures the
 * chip at probe, polls it from a SCHED_FIFO 98 kthread every 3 ms and hands the app a 16-bit status word. This module
 * is that driver moved to userspace, line for line where it matters:
 *  - SPI mode 3 (CDC_SPI_MODE), 1.5 MHz (board-mx6q_sabresd.c cdc_spi_device), 32-bit words;
 *  - one 32-bit word per register = (0xE000 | addr) << 16 | data for a write, 0xE400 | addr for a read (the data half
 *    is clocked back on MISO); every word carries its own command and CS is negated between words (stock spi_imx sets
 *    SBBCTRL = SS_CTL with a 32-bit burst length; ad714x-spi.c also frames one register per CS);
 *  - init = ConfigAD7147 (8-stage PAD_NUM 8 table, PWR_CONTROL 0x0270) + RbcInitProc (forced calibration, 3 x
 *    (100 ms + status read), InitialiseSlider);
 *  - tick = TimerCDCProc (REDUCE_TIME variant, incl. its case fall-throughs), position = GetNewSliderUpdate;
 *  - output = the 16-bit status, published only when it changes, as the 4-byte frame the stock app reads from
 *    /dev/cdc_spi2.0 (rx bytes 4): bytes 0-1 = status little-endian, bytes 2-3 = 0.
 * Status word: bit 15 = finger on the strip, bit 10 = two fingers, bit 11 = big finger (>= 4 stages), bits 0..6 =
 * position 0..127 (0 = stage 0 end). EMBER16 (src/panel.c cdc_loop) turns that into strip_value = ((0x7f - b0) & 0x7f)
 * | b1 << 8. There is NO pressure value: stock gives position + contact only.
 *
 * Differences from stock, on purpose:
 *  - no hard reset ever: stock's watchdog (CheckCDCProc every ~1 s, or no xINT for 1 s) calls ResetCDCProc, which
 *    power-cycles the strip through cdc_pcon. Here the same checks only REPORT (sc_health_t); the caller may re-run
 *    the register init (soft), never the power cycle;
 *  - the MOSI half of a read word is 0 (stock sends whatever was in the caller's buffer; the chip ignores it);
 *  - CS between words comes from cs_change on a GPIO chip select (6.12 DTS: cs-gpios GPIO4_IO24) instead of the native
 *    SS pad; each ReadFromAD7147 / WriteToAD7147 call is one SPI_IOC_MESSAGE, as stock's one spi_sync per call.
 *
 * Split: strip_spidev_core.c is pure (wire words, init table, tick state machine, slider maths, health check) and is
 * unit-tested on the Mac against a fake chip; strip_spidev.c is the Linux I/O (spidev + gpio-cdev). */
#ifndef STRIP_SPIDEV_H
#define STRIP_SPIDEV_H
#include <stddef.h>
#include <stdint.h>

/* ---------------- AD7147 registers (rmx_cdc.h; same values in the in-tree ad714x.c) ---------------- */
#define SC_PWR_CONTROL 0x000
#define SC_STAGE_CAL_EN 0x001
#define SC_AMB_COMP_CTRL0 0x002
#define SC_AMB_COMP_CTRL1 0x003
#define SC_AMB_COMP_CTRL2 0x004
#define SC_STAGE_LOW_INT_EN 0x005
#define SC_STAGE_HIGH_INT_EN 0x006
#define SC_STAGE_COMPLETE_INT_EN 0x007
#define SC_STAGE_LOW_LIMIT_INT 0x008     /* status, read 3 at a time (0x08..0x0A) */
#define SC_STAGE_HIGH_LIMIT_INT 0x009
#define SC_STAGE_COMPLETE_LIMIT_INT 0x00A
#define SC_ADCRESULT_S0 0x00B
#define SC_DEVID 0x017                   /* (id & 0xFFF0) == 0x1470 */
#define SC_STAGE0_CONNECTION 0x080       /* + 8 per stage, 8 words each */
#define SC_STAGE0_AMBIENT 0x0F1          /* + 36 per stage (bank 3) */
#define SC_STAGE0_MAX_AVG 0x0F9
#define SC_STAGE0_UPP_THRES 0x0FA
#define SC_STAGE0_MIN_AVG 0x100
#define SC_STAGE0_LWR_THRES 0x101
#define SC_REGS_PER_STAGE 36
#define SC_NREGS 24                      /* bank 1 mirror 0x00..0x17 (guwAD7147Registers) */

#define SC_SENSORS 8                     /* NB_OF_SENSORS_FOR_SLIDER, stages 0..7 = CIN0..CIN7 */
#define SC_STAGES_USED 0x00FF            /* STAGES_USED_FOR_SLIDER = POWER_UP_INTERRUPT */
#define SC_PWR_CONTROL_VALUE 0x0270      /* 8 stages, decimation 64, full power (CheckCDCPwrCon) */
#define SC_DEVID_MASK 0xFFF0
#define SC_DEVID_VALUE 0x1470
#define SC_STATUS_INVALID 0x7F00         /* CDC_INVALID_STATUS_VALUE */
#define SC_FRAME 4                       /* the stock app's rx bytes */
#define SC_TICK_US 3000                  /* CDC_SPI_TIMER_INTERVAL, CONFIG_HZ=1000 */
#define SC_WATCH_TICKS (1000 / 3)        /* gudCdcWatchCounter > 1000/3 */

/* ---------------- wire words ---------------- */
uint32_t sc_word_write(uint16_t addr, uint16_t data);    /* 0xE000 | addr (10 bits) in the high half */
uint32_t sc_word_read(uint16_t addr);                    /* 0xE400 | addr, data half 0 */
/* the 4 bytes handed to spidev for one word: bpw 32 = the CPU's little-endian u32 (what stock builds: data lo, data
 * hi, cmd lo, cmd hi; the controller sends the word MSB first); bpw 8 = wire order (cmd hi first) */
void sc_word_bytes(uint32_t w, int bpw, uint8_t out[4]);
uint32_t sc_bytes_word(const uint8_t in[4], int bpw);    /* the inverse (RX) */

/* ---------------- register I/O seen by the core ---------------- */
/* read n registers starting at addr (one word per register, addresses addr, addr+1, ...); write likewise.
 * Return 0 = ok. int_level: xINT level 0/1 (active low), < 0 = unknown. */
typedef struct {
    int (*read)(void *ctx, uint16_t addr, int n, uint16_t *out);
    int (*write)(void *ctx, uint16_t addr, int n, const uint16_t *val);
    int (*int_level)(void *ctx);
    void (*sleep_ms)(void *ctx, int ms);
    void *ctx;
} sc_io_t;

/* ---------------- init (ConfigAD7147, PAD_NUM 8) ---------------- */
typedef struct { uint16_t addr; uint8_t n; uint16_t val[8]; } sc_write_t;
#define SC_INIT_WRITES 15
/* the 15 block writes ConfigAD7147 makes, in order (8 x 8 stage words, 4 x 8 unused stages, PWR_CONTROL,
 * AMB_COMP_CTRL0..STAGE_COMPLETE_INT_EN, STAGE_CAL_EN) */
const sc_write_t *sc_init_table(void);

/* ---------------- state (the driver's globals) ---------------- */
enum { SC_RBC_WAKEUP = 0, SC_RBC_WAIT = 10, SC_RBC_GET_ADC1, SC_RBC_GET_POSITION = 27 };   /* rmx_cdc.h enum: WAIT 10, ADC1..8 11..18, AMBIENT1..8 19..26, POSITION 27 */

typedef struct {
    uint16_t regs[SC_NREGS];             /* guwAD7147Registers */
    uint16_t ambient[SC_SENSORS];        /* guwAmbientValues */
    uint32_t sensor[SC_SENSORS];         /* gudSensorValues = |ADC - ambient| */
    uint16_t slider_status;              /* guwSliderStatus */
    uint8_t slider_flag;
    uint8_t first_touch;                 /* gubPositionOnFirstTouchRecorded: stock never sets it to 1 */
    uint16_t slider_pos, avg_pos, avg_pos2;
    int16_t unscaled;
    uint32_t proc_status;                /* gudCdcProcStatus */
    uint8_t init_counter;                /* gubInterruptCounterForInitialisation */
    uint16_t low_old[2], high_old[2];
    uint16_t int_count;                  /* gubCDCIntCnt (xINT seen since the last health check) */
    uint32_t watch_counter;
    int check_mode;                      /* cdcCheckCDCProc_mode 0..11 */
    uint16_t chk_adc[SC_SENSORS], chk[SC_SENSORS][5];
    uint8_t err_devid, err_pwr, err_res[SC_SENSORS], err_resch[SC_SENSORS], err_amb[SC_SENSORS], err_ambch[SC_SENSORS];
    uint32_t force_cal_count;            /* gudIfCdcForceCalibrationCount */
    /* published output (cdc_spi_check_rxbuf: rx_buf vs rx_bufold over the 4 rx bytes) */
    uint8_t frame[SC_FRAME];
    int frame_new;                       /* 1 = frame changed on this tick */
    uint16_t global_status;
    /* counters for tools */
    long ticks, int_low, published, forced_cals, io_errors;
} sc_state_t;

/* ---------------- health (CheckCDCProc + the 1 s xINT check) ---------------- */
enum {
    SC_HEALTH_OK = 0,
    SC_HEALTH_DEVID,                     /* (id & 0xFFF0) != 0x1470, 3 checks in a row */
    SC_HEALTH_PWRCON,                    /* PWR_CONTROL != 0x0270, 3 in a row */
    SC_HEALTH_RESULT_ZERO,               /* a stage result == 0 */
    SC_HEALTH_RESULT_RANGE,              /* |result - 0x8000| > 0x4000 */
    SC_HEALTH_AMBIENT,                   /* ambient outside min/max avg or thresholds */
    SC_HEALTH_AMBIENT_RANGE,             /* |ambient - 0x8000| > 0x4000 */
    SC_HEALTH_NO_INT                     /* no xINT low seen for ~1 s */
};
typedef struct { int code, stage; uint16_t value; } sc_health_t;
const char *sc_health_str(int code);

/* stock's per-value checks (pure; exposed for tests) */
int sc_check_devid(uint16_t id);
int sc_check_pwrcon(uint16_t v);
int sc_check_result(uint16_t adc);
int sc_check_result_change(uint16_t adc);
int sc_check_ambient(uint16_t amb, uint16_t max_avg, uint16_t upp, uint16_t min_avg, uint16_t lwr);
int sc_check_ambient_change(uint16_t amb);

/* ---------------- the algorithm ---------------- */
void sc_state_init(sc_state_t *s);      /* InitializeCDCVari */
/* ConfigAD7147 + RbcInitProc (forced calibration, 3 x (100 ms + status read), InitialiseSlider). 0 = ok. */
int sc_chip_init(sc_state_t *s, const sc_io_t *io);
/* ConfigAD7147 only (the register writes, then the status read that clears xINT) */
int sc_config(sc_state_t *s, const sc_io_t *io);
void sc_force_calibration(sc_state_t *s, const sc_io_t *io);
void sc_initialise_slider(sc_state_t *s, const sc_io_t *io);
/* one 3 ms tick (TimerCDCProc). Fills s->frame / s->frame_new. If the health check fails, *h gets the reason and the
 * function returns 1 (stock would power-cycle the strip here; the caller decides: report, or sc_chip_init). */
int sc_tick(sc_state_t *s, const sc_io_t *io, sc_health_t *h);
/* GetNewSliderUpdate on the current s->regs[HIGH_LIMIT] + s->sensor[] */
uint16_t sc_slider_update(sc_state_t *s);
/* FindHighestAndLowestStagesUsed: bit 0 = two fingers, bit 1 = big finger */
uint8_t sc_touch_error(uint16_t high_status, uint16_t lowest_stage, int nstages, int big_finger_level);

/* the stock app / EMBER16 side (src/panel.c cdc_loop): frame -> strip_value (bit 15 contact, & 0x7f = 0 bottom..127
 * top). Here so the tests can prove both backends feed EMBER16 the same number. */
int sc_ember16_value(const uint8_t frame[SC_FRAME]);
int sc_status_str(uint16_t st, char *out, size_t len);

/* the write gate every register write passes in strip_spidev.c (io_write): only the setup registers ConfigAD7147 /
 * ForceCalibration write (bank 1 0x000..0x007, bank 2 stage setup 0x080..0x0DF), and PWR_CONTROL only as 0x0270
 * (so no SW_RESET / power-mode change can ever be written). 0 = allowed. */
int sc_write_allowed(uint16_t addr, uint16_t val);

/* ---------------- the app backend (plat_panel_mainline.h, [hwpins]) ---------------- */
/* the chip still holds stock's configuration (as after a kexec from stock): DEVID 0x147x, PWR_CONTROL 0x0270,
 * STAGE_CAL_EN 0x00FF, STAGE_COMPLETE_INT_EN 0x0080. Reads only. 1 = configured. */
int sc_chip_configured(const sc_io_t *io, uint16_t *devid);
enum { SC_START_NO_CHIP = -1, SC_START_AS_CONFIGURED = 1, SC_START_FULL_INIT = 2 };
/* start the strip for the app: state reset, then
 *  - DEVID not 0x147x (no answer: unpowered, wrong wiring): SC_START_NO_CHIP, nothing written;
 *  - chip as stock configured it and !force_full: InitialiseSlider only (reads; the strip612 --no-init path that ran
 *    on the unit 2026-12-17): SC_START_AS_CONFIGURED;
 *  - else ConfigAD7147 + RbcInitProc (sc_chip_init, ~300 ms of sleeps): SC_START_FULL_INIT (SC_START_NO_CHIP on SPI
 *    errors). */
int sc_app_start(sc_state_t *s, const sc_io_t *io, int force_full, uint16_t *devid);

/* ---------------- device path rule (pure part) ---------------- */
/* only /dev/spidev2.0 (ECSPI3 = bus 2, CS0 = the strip). 0 = allowed. */
int sc_path_allowed(const char *path, char *why, size_t len);

/* ---------------- Linux I/O (strip_spidev.c) ---------------- */
enum { SC_PCON_KEEP = 0, SC_PCON_ON = 1 };     /* never a mode that drives it low */
enum { SC_INT_GPIO = 0, SC_INT_OFF = 1 };      /* OFF: treat xINT as always asserted (status read every WAIT tick) */
typedef struct {
    const char *dev;                     /* /dev/spidev2.0 */
    int mode;                            /* 3 */
    int bpw;                             /* 32 (stock) or 8 */
    uint32_t speed_hz;                   /* 1500000 */
    int pcon;                            /* SC_PCON_KEEP: lineinfo only; SC_PCON_ON: request output-high (stock probe) */
    int intr;                            /* SC_INT_GPIO / SC_INT_OFF */
    int period_us;                       /* 3000 */
    int skip_of_check;                   /* 1 = do not require of_node "strip" (still bus 2 CS 0) */
} sc_cfg_t;
void sc_cfg_default(sc_cfg_t *c);

typedef struct {
    int fd, int_fd, pcon_fd;
    sc_cfg_t cfg;
    long long next_ns;
    long xfer_errors, overruns, words, refused;
    char int_desc[128], pcon_desc[128];
    sc_io_t io;
} sc_dev_t;

int sc_open(sc_dev_t *d, const sc_cfg_t *cfg, char *err, size_t len);
int sc_info_line(sc_dev_t *d, char *out, size_t len);
/* sleep to the next 3 ms tick (absolute clock; late by > a tick = resync, counted in overruns). -1 = EINTR */
int sc_wait_tick(sc_dev_t *d);
/* stop: close the fds. No chip writes (stock's app only stops the driver's timer). The PCON line, if requested,
 * is released: gpio-cdev leaves an output at its last value. */
void sc_close(sc_dev_t *d);

#endif
