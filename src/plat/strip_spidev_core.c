/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [strip612] Pure part of the 6.12 touch strip backend: wire words, the stock init table, the 3 ms tick state machine,
 * the slider maths and the health checks. A port of Pioneer's cdc_spi.c (GPLv2 1.30, arch/arm/mach-mx6/cdc_spi.c with
 * rmx_cdc.h, PAD_NUM 8, CDC_DECIMATION 64, CONFIG_CDC_SPI_REDUCE_TIME=y); function names in the comments are the
 * stock ones. No OS calls here: built and tested on the Mac (tools/strip612_test.sh). */
#include <stdio.h>
#include <string.h>
#include "strip_spidev.h"

/* ---------------- wire words (CapacitanceToDigitalConverterWriteWord / ReadWord) ---------------- */
uint32_t sc_word_write(uint16_t addr, uint16_t data) { return (uint32_t)(0xE000u | (addr & 0x03FFu)) << 16 | data; }
uint32_t sc_word_read(uint16_t addr) { return (uint32_t)(0xE400u | (addr & 0x03FFu)) << 16; }

void sc_word_bytes(uint32_t w, int bpw, uint8_t out[4])
{
    if (bpw == 32) {                     /* stock snd_buf: data lo, data hi, cmd lo, cmd hi (u32 on a LE CPU) */
        out[0] = (uint8_t)w; out[1] = (uint8_t)(w >> 8); out[2] = (uint8_t)(w >> 16); out[3] = (uint8_t)(w >> 24);
    } else {                             /* bpw 8: wire order */
        out[0] = (uint8_t)(w >> 24); out[1] = (uint8_t)(w >> 16); out[2] = (uint8_t)(w >> 8); out[3] = (uint8_t)w;
    }
}

uint32_t sc_bytes_word(const uint8_t in[4], int bpw)
{
    if (bpw == 32) return (uint32_t)in[0] | (uint32_t)in[1] << 8 | (uint32_t)in[2] << 16 | (uint32_t)in[3] << 24;
    return (uint32_t)in[0] << 24 | (uint32_t)in[1] << 16 | (uint32_t)in[2] << 8 | (uint32_t)in[3];
}

/* ---------------- ConfigAD7147, PAD_NUM == 8 ---------------- */
#define SENS 0x2020                      /* uwSensitivity */
static const sc_write_t INIT[SC_INIT_WRITES] = {
    /* bank 2: stage n = CIN n (+), others to bias; AFE offset 0x0100, sensitivity, then the 4 offset / clamp words */
    { 0x080, 8, { 0xFFFE, 0x1FFF, 0x0100, SENS, 3100, 3100, 2480, 2480 } },   /* stage 0 - CIN0 - S0 */
    { 0x088, 8, { 0xFFFB, 0x1FFF, 0x0100, SENS, 2850, 2850, 2280, 2280 } },   /* stage 1 - CIN1 */
    { 0x090, 8, { 0xFFEF, 0x1FFF, 0x0100, SENS, 2750, 2750, 2200, 2200 } },   /* stage 2 - CIN2 */
    { 0x098, 8, { 0xFFBF, 0x1FFF, 0x0100, SENS, 2900, 2900, 2320, 2320 } },   /* stage 3 - CIN3 */
    { 0x0A0, 8, { 0xFEFF, 0x1FFF, 0x0100, SENS, 2900, 2900, 2320, 2320 } },   /* stage 4 - CIN4 */
    { 0x0A8, 8, { 0xFBFF, 0x1FFF, 0x0100, SENS, 2800, 2800, 2240, 2240 } },   /* stage 5 - CIN5 */
    { 0x0B0, 8, { 0xEFFF, 0x1FFF, 0x0100, SENS, 2850, 2850, 2280, 2280 } },   /* stage 6 - CIN6 */
    { 0x0B8, 8, { 0xFFFF, 0x1FFE, 0x0100, SENS, 3050, 3050, 2440, 2440 } },   /* stage 7 - CIN7 */
    { 0x0C0, 8, { 0xFFFF, 0x1FFF, 0, 0, 0, 0, 0, 0 } },                     /* stages 8..11 not connected */
    { 0x0C8, 8, { 0xFFFF, 0x1FFF, 0, 0, 0, 0, 0, 0 } },
    { 0x0D0, 8, { 0xFFFF, 0x1FFF, 0, 0, 0, 0, 0, 0 } },
    { 0x0D8, 8, { 0xFFFF, 0x1FFF, 0, 0, 0, 0, 0, 0 } },
    /* bank 1 */
    { SC_PWR_CONTROL, 1, { SC_PWR_CONTROL_VALUE } },                         /* 8 stages, decimation 64 */
    { SC_AMB_COMP_CTRL0, 6, { 0x32F2, 0x0119, 0x0832, 0x0000, 0x0000, 0x0080 } }, /* AMB 0..2, low/high int off, complete int = stage 7 */
    { SC_STAGE_CAL_EN, 1, { 0x00FF } },                                      /* calibration on for stages 0..7, last */
};
const sc_write_t *sc_init_table(void) { return INIT; }

/* ---------------- state ---------------- */
void sc_state_init(sc_state_t *s)        /* InitializeCDCVari (+ the zeroed globals of a fresh module) */
{
    memset(s, 0, sizeof *s);
    s->proc_status = SC_RBC_WAKEUP;
}

static int rd(sc_state_t *s, const sc_io_t *io, uint16_t a, int n, uint16_t *out)
{
    const int r = io->read(io->ctx, a, n, out);
    if (r) s->io_errors++;
    return r;
}
static int wr(sc_state_t *s, const sc_io_t *io, uint16_t a, int n, const uint16_t *v)
{
    const int r = io->write(io->ctx, a, n, v);
    if (r) s->io_errors++;
    return r;
}

int sc_config(sc_state_t *s, const sc_io_t *io)    /* ConfigAD7147 */
{
    int i, j, r = 0;
    for (i = 0; i < SC_INIT_WRITES; i++) {
        const sc_write_t *w = &INIT[i];
        if (w->addr < SC_NREGS) for (j = 0; j < w->n; j++) s->regs[w->addr + j] = w->val[j];  /* bank 1 mirror */
        r |= wr(s, io, w->addr, w->n, w->val);
    }
    r |= rd(s, io, SC_STAGE_LOW_LIMIT_INT, 3, &s->regs[SC_STAGE_LOW_LIMIT_INT]);    /* clears xINT */
    return r;
}

void sc_force_calibration(sc_state_t *s, const sc_io_t *io)    /* ForceCalibration */
{
    rd(s, io, SC_AMB_COMP_CTRL0, 1, &s->regs[SC_AMB_COMP_CTRL0]);
    s->regs[SC_AMB_COMP_CTRL0] |= 0x4000;                                     /* "forced cal" bit */
    wr(s, io, SC_AMB_COMP_CTRL0, 1, &s->regs[SC_AMB_COMP_CTRL0]);
    rd(s, io, SC_AMB_COMP_CTRL0, 1, &s->regs[SC_AMB_COMP_CTRL0]);             /* read back */
    s->forced_cals++;
}

void sc_initialise_slider(sc_state_t *s, const sc_io_t *io)    /* InitialiseSlider */
{
    int i;
    rd(s, io, SC_ADCRESULT_S0, SC_SENSORS, &s->regs[SC_ADCRESULT_S0]);
    for (i = 0; i < SC_SENSORS; i++) {
        rd(s, io, (uint16_t)(SC_STAGE0_AMBIENT + i * SC_REGS_PER_STAGE), 1, &s->ambient[i]);
        s->sensor[i] = 0;
    }
    s->slider_status = 0x007F;
}

int sc_chip_init(sc_state_t *s, const sc_io_t *io)    /* InitializeCDCApp = ConfigAD7147 + RbcInitProc */
{
    int r, k;
    s->init_counter = 0;
    r = sc_config(s, io);
    if (r) return r;                     /* stock: printk and no RbcInitProc */
    sc_force_calibration(s, io);
    for (k = 0; k < 3; k++) {
        if (io->sleep_ms) io->sleep_ms(io->ctx, 100);
        rd(s, io, SC_STAGE_LOW_LIMIT_INT, 3, &s->regs[SC_STAGE_LOW_LIMIT_INT]);
    }
    sc_initialise_slider(s, io);
    s->init_counter = 3 + 2;             /* NB_OF_INT + 2 */
    s->proc_status = SC_RBC_WAIT;
    return 0;
}

/* [hwpins] the app backend's start (strip_spidev.h) */
int sc_chip_configured(const sc_io_t *io, uint16_t *devid)
{
    uint16_t id = 0, pwr = 0, cal = 0, cc = 0;
    if (io->read(io->ctx, SC_DEVID, 1, &id)) id = 0;
    if (devid) *devid = id;
    if (!sc_check_devid(id)) return 0;
    if (io->read(io->ctx, SC_PWR_CONTROL, 1, &pwr) || io->read(io->ctx, SC_STAGE_CAL_EN, 1, &cal) ||
        io->read(io->ctx, SC_STAGE_COMPLETE_INT_EN, 1, &cc)) return 0;
    return pwr == SC_PWR_CONTROL_VALUE && cal == 0x00FF && cc == 0x0080;
}

int sc_app_start(sc_state_t *s, const sc_io_t *io, int force_full, uint16_t *devid)
{
    uint16_t id = 0;
    const int conf = sc_chip_configured(io, &id);
    if (devid) *devid = id;
    sc_state_init(s);
    if (!sc_check_devid(id)) return SC_START_NO_CHIP;
    if (conf && !force_full) {                               /* strip612 --no-init: reads only */
        sc_initialise_slider(s, io);
        s->init_counter = 3 + 2;
        s->proc_status = SC_RBC_WAIT;
        return SC_START_AS_CONFIGURED;
    }
    return sc_chip_init(s, io) ? SC_START_NO_CHIP : SC_START_FULL_INIT;
}

/* ---------------- slider maths ---------------- */
uint8_t sc_touch_error(uint16_t st, uint16_t lowest, int nstages, int big)   /* FindHighestAndLowestStagesUsed */
{
    uint16_t sh = lowest;
    int i;
    uint8_t lo = 0xFF, hi = 0xFF, lo_f = 0, hi_f = 0, cnt = 0, two = 0, bigf = 0;
    for (i = 0; i < nstages; i++) {
        if ((st & sh) == sh) {
            if (lo_f == 0) { lo = (uint8_t)i; lo_f = 1; }
            if (i == nstages - 1 && lo_f == 1 && hi_f == 0) { hi = (uint8_t)i; hi_f = 1; }
        } else if ((st & sh) == 0 && lo_f == 1 && hi_f == 0) { hi = (uint8_t)(i - 1); hi_f = 1; }
        sh = (uint16_t)(sh << 1);
    }
    sh = lowest;
    for (i = 0; i < nstages; i++) {
        if ((st & sh) == sh) {
            cnt++;
            if (i > hi || i < lo) two = 1;
        }
        sh = (uint16_t)(sh << 1);
    }
    if (cnt >= big) bigf = 1;
    return (uint8_t)(two | bigf << 1);
}

uint16_t sc_slider_update(sc_state_t *s)    /* GetNewSliderUpdate, PAD_NUM 8 */
{
    const uint16_t hs = s->regs[SC_STAGE_HIGH_LIMIT_INT];
    const uint8_t err = sc_touch_error(hs, 0x0001, SC_SENSORS, 4);   /* NUMBER_OF_SENSORS_ON_FOR_BIG_FINGER */
    if ((hs & SC_STAGES_USED) != 0) { s->slider_status &= 0xBFFF; s->slider_flag = 1; }
    else { s->first_touch = 0; s->slider_flag = 0; s->slider_status &= 0x7FFF; }
    if (s->slider_flag == 1 && (err & 0x01) != 0x01) {
        const uint32_t *v = s->sensor;
        int32_t mean, rev, tot, diff;
        int i;
        uint32_t m = v[0], r = v[7];
        for (i = 1; i < SC_SENSORS; i++) m += v[i] * 30u * (uint32_t)i;          /* WEIGHT_FACTOR 30 */
        for (i = 0; i < SC_SENSORS - 1; i++) r += v[i] * 30u * (uint32_t)(7 - i);
        mean = (int32_t)m; rev = (int32_t)r;
        tot = mean + rev; diff = mean - rev;
        /* stock: (((mean - rev) << 10) / tot * 100) >> 10, then + 70 (DISPLACEMENT_FACTOR / _OFFSET). The left shift
         * is written as * 1024 (same bits, no signed-shift UB); the right shift of a negative int is arithmetic on
         * both gcc-arm (stock) and clang, as here. */
        if (tot == 0) s->unscaled = 0;
        else if (tot <= 0xFFFFF) s->unscaled = (int16_t)(((diff * 1024) / tot * 100 >> 10) + 70);
        else s->unscaled = (int16_t)(((diff / (tot >> 10)) * 100 >> 10) + 70);
        if (s->unscaled < 0) s->unscaled = 0;
        s->slider_pos = (uint16_t)(((uint32_t)s->unscaled * 868u) >> 10);     /* POSITION_RATIO ~ 0.85 */
        if (s->first_touch == 0) { s->avg_pos = s->slider_pos; s->avg_pos2 = s->slider_pos; }  /* stock never leaves 0 */
        else if (s->first_touch == 1) {
            const uint16_t t = (uint16_t)(s->avg_pos * 6 + s->slider_pos * 4);
            s->avg_pos = t / 10; s->avg_pos2 = s->avg_pos;
        }
        if (s->avg_pos2 > 127) s->avg_pos2 = 127;                              /* NUMBER_OF_POSITIONS */
    }
    s->slider_status &= 0xF3FF;
    s->slider_status |= (uint16_t)((err << 2) << 8);
    if (s->slider_flag == 1) {
        s->slider_status |= 0x8000;
        if ((err & 0x01) != 0x01) { s->slider_status &= 0xBC00; s->slider_status |= s->avg_pos2; }
    } else s->slider_status &= 0x0FFF;
    return s->slider_status;
}

/* ---------------- health checks (CheckCDCProc) ---------------- */
int sc_check_devid(uint16_t id) { return (id & SC_DEVID_MASK) == SC_DEVID_VALUE; }
int sc_check_pwrcon(uint16_t v) { return v == SC_PWR_CONTROL_VALUE; }
int sc_check_result(uint16_t adc) { return adc != 0; }
static int mid_ok(uint16_t x) { const uint16_t d = x > 0x8000 ? (uint16_t)(x - 0x8000) : (uint16_t)(0x8000 - x); return d <= 0x4000; }
int sc_check_result_change(uint16_t adc) { return mid_ok(adc); }
int sc_check_ambient(uint16_t a, uint16_t max_avg, uint16_t upp, uint16_t min_avg, uint16_t lwr)
{
    return !(a > max_avg || a > upp || a < min_avg || a < lwr);
}
int sc_check_ambient_change(uint16_t a) { return mid_ok(a); }

const char *sc_health_str(int c)
{
    switch (c) {
    case SC_HEALTH_OK: return "ok";
    case SC_HEALTH_DEVID: return "device id not 0x147x (3 checks in a row)";
    case SC_HEALTH_PWRCON: return "PWR_CONTROL not 0x0270 (3 checks in a row)";
    case SC_HEALTH_RESULT_ZERO: return "stage result 0 (3 checks in a row)";
    case SC_HEALTH_RESULT_RANGE: return "stage result more than 0x4000 from mid-scale (3 checks in a row)";
    case SC_HEALTH_AMBIENT: return "ambient outside its min/max average or thresholds (3 checks in a row)";
    case SC_HEALTH_AMBIENT_RANGE: return "ambient more than 0x4000 from mid-scale (3 checks in a row)";
    case SC_HEALTH_NO_INT: return "no xINT for ~1 s";
    }
    return "?";
}

/* count a failed / passed check like stock: 3 failures in a row = report (and the counter restarts) */
static int count(uint8_t *c, int ok)
{
    if (ok) { *c = 0; return 0; }
    if (++*c >= 3) { *c = 0; return 1; }
    return 0;
}

/* REDUCE_TIME variant: the reads are spread over 11 ticks (mode 1..10 read, 11 checks). Returns SC_HEALTH_*. */
static int check_proc(sc_state_t *s, const sc_io_t *io, sc_health_t *h)
{
    int i;
    uint16_t id = 0, pwr = 0;
    const int m = s->check_mode;
    if (m == 1) { s->check_mode = 2; rd(s, io, SC_ADCRESULT_S0, 8, s->chk_adc); return 0; }
    if (m == 2) {
        s->check_mode = 3;
        for (i = 0; i < 8; i++) rd(s, io, (uint16_t)(SC_STAGE0_AMBIENT + i * SC_REGS_PER_STAGE), 1, &s->chk[i][0]);
        return 0;
    }
    if (m >= 3 && m <= 6) {              /* MAX_AVG + UPP_THRES, two stages per tick */
        const int st = (m - 3) * 2;
        s->check_mode = m + 1;
        for (i = st; i < st + 2; i++) rd(s, io, (uint16_t)(SC_STAGE0_MAX_AVG + i * SC_REGS_PER_STAGE), 2, &s->chk[i][1]);
        return 0;
    }
    if (m >= 7 && m <= 10) {             /* MIN_AVG + LWR_THRES */
        const int st = (m - 7) * 2;
        s->check_mode = m + 1;
        for (i = st; i < st + 2; i++) rd(s, io, (uint16_t)(SC_STAGE0_MIN_AVG + i * SC_REGS_PER_STAGE), 2, &s->chk[i][3]);
        return 0;
    }
    if (m != 11) return 0;
    s->check_mode = 0;
    rd(s, io, SC_DEVID, 1, &id);
    if (count(&s->err_devid, sc_check_devid(id))) { h->code = SC_HEALTH_DEVID; h->stage = -1; h->value = id; return h->code; }
    rd(s, io, SC_PWR_CONTROL, 1, &pwr);
    if (count(&s->err_pwr, sc_check_pwrcon(pwr))) { h->code = SC_HEALTH_PWRCON; h->stage = -1; h->value = pwr; return h->code; }
    for (i = 0; i < SC_SENSORS; i++) {
        const uint16_t a = s->chk_adc[i], amb = s->chk[i][0];
        h->stage = i;
        if (count(&s->err_res[i], sc_check_result(a))) { h->code = SC_HEALTH_RESULT_ZERO; h->value = a; return h->code; }
        if (count(&s->err_resch[i], sc_check_result_change(a))) { h->code = SC_HEALTH_RESULT_RANGE; h->value = a; return h->code; }
        if (count(&s->err_amb[i], sc_check_ambient(amb, s->chk[i][1], s->chk[i][2], s->chk[i][3], s->chk[i][4]))) {
            h->code = SC_HEALTH_AMBIENT; h->value = amb; return h->code;
        }
        if (count(&s->err_ambch[i], sc_check_ambient_change(amb))) { h->code = SC_HEALTH_AMBIENT_RANGE; h->value = amb; return h->code; }
    }
    return 0;
}

/* ---------------- one tick (TimerCDCProc, REDUCE_TIME) ---------------- */
int sc_tick(sc_state_t *s, const sc_io_t *io, sc_health_t *h)
{
    int lvl, i, bad = 0;
    sc_health_t dummy;
    if (!h) h = &dummy;
    memset(h, 0, sizeof *h);
    s->frame_new = 0;
    s->ticks++;
    if (s->force_cal_count) s->force_cal_count--;
    lvl = io->int_level ? io->int_level(io->ctx) : -1;
    if (lvl < 0) lvl = 0;                /* no xINT line: treat as asserted (status read every WAIT tick) */

    switch (s->proc_status) {
    case SC_RBC_WAIT:
        if (lvl == 0) {
            s->int_low++;
            s->int_count++;
            s->low_old[1] = s->low_old[0]; s->high_old[1] = s->high_old[0];
            s->low_old[0] = s->regs[SC_STAGE_LOW_LIMIT_INT]; s->high_old[0] = s->regs[SC_STAGE_HIGH_LIMIT_INT];
            rd(s, io, SC_STAGE_LOW_LIMIT_INT, 3, &s->regs[SC_STAGE_LOW_LIMIT_INT]);
            s->proc_status = SC_RBC_GET_ADC1;
            break;
        }
        /* fall through - stock recomputes from the last status when xINT is high */
    case SC_RBC_GET_ADC1:
        if ((s->regs[SC_STAGE_HIGH_LIMIT_INT] & SC_STAGES_USED) != 0) {
            rd(s, io, SC_ADCRESULT_S0, 8, &s->regs[SC_ADCRESULT_S0]);
            for (i = 0; i < SC_SENSORS; i++) {
                int d;
                rd(s, io, (uint16_t)(SC_STAGE0_AMBIENT + i * SC_REGS_PER_STAGE), 1, &s->ambient[i]);
                d = (int)s->regs[SC_ADCRESULT_S0 + i] - (int)s->ambient[i];     /* rmx_cdc_abs(ADC - ambient) */
                s->sensor[i] = (uint32_t)(d >= 0 ? d : -d);
            }
        } else {
            s->proc_status = SC_RBC_GET_POSITION;
            break;
        }
        /* fall through */
    case SC_RBC_GET_POSITION:
        if (s->init_counter < 3 + 2) {
            if (s->init_counter == 3 - 1) {
                sc_initialise_slider(s, io);
                s->init_counter++;
                s->proc_status = SC_RBC_WAIT;
                break;
            }
            s->init_counter++;
        }
        if (s->init_counter >= 3) {
            if ((s->low_old[0] & SC_STAGES_USED) && (s->low_old[1] & SC_STAGES_USED) &&
                (s->regs[SC_STAGE_LOW_LIMIT_INT] & SC_STAGES_USED)) {
                if (s->high_old[0] == 0 && s->high_old[1] == 0 && s->regs[SC_STAGE_HIGH_LIMIT_INT] == 0) {
                    sc_force_calibration(s, io);
                    s->force_cal_count = 1600;
                    s->init_counter = 0;
                }
            } else {
                uint8_t f[SC_FRAME];
                s->global_status = sc_slider_update(s);
                f[0] = (uint8_t)s->global_status; f[1] = (uint8_t)(s->global_status >> 8); f[2] = f[3] = 0;
                if (memcmp(f, s->frame, SC_FRAME) != 0) {          /* cdc_spi_check_rxbuf: changes only */
                    memcpy(s->frame, f, SC_FRAME);
                    s->frame_new = 1;
                    s->published++;
                }
            }
        }
        s->proc_status = SC_RBC_WAIT;
        break;
    default:
        s->proc_status = SC_RBC_WAIT;
        break;
    }

    /* the ~1 s watchdog: stock power-cycles the strip on a failure (ResetCDCProc). Here: report only. */
    s->watch_counter++;
    if (s->watch_counter > SC_WATCH_TICKS || s->check_mode) {
        if (!s->check_mode) s->check_mode = 1;
        s->watch_counter = 0;
        if (check_proc(s, io, h)) bad = 1;
        if (!bad && s->int_count == 0) { h->code = SC_HEALTH_NO_INT; h->stage = -1; bad = 1; }
        if (!s->check_mode) {
            if (!bad && s->int_count == 0) { h->code = SC_HEALTH_NO_INT; h->stage = -1; bad = 1; }
            s->int_count = 0;
        }
    }
    return bad;
}

/* ---------------- app side ---------------- */
int sc_ember16_value(const uint8_t b[SC_FRAME]) { return ((0x7f - b[0]) & 0x7f) | b[1] << 8; }   /* panel.c cdc_loop */

int sc_status_str(uint16_t st, char *out, size_t len)
{
    const int touch = (st >> 15) & 1;
    return snprintf(out, len, "status %04x: %s pos %3d (EMBER16 %3d)%s%s", st, touch ? "TOUCH" : "-----", st & 0x7f,
                    (0x7f - (st & 0x7f)) & 0x7f, (st & 0x0400) ? " two-fingers" : "", (st & 0x0800) ? " big-finger" : "");
}

void sc_cfg_default(sc_cfg_t *c)
{
    memset(c, 0, sizeof *c);
    c->dev = "/dev/spidev2.0";
    c->mode = 3;                         /* CDC_SPI_MODE SPI_MODE_3 */
    c->bpw = 32;                         /* CDC_SPI_BITS_PER_WORD */
    c->speed_hz = 1500000;               /* board-mx6q_sabresd.c cdc_spi_device .max_speed_hz */
    c->pcon = SC_PCON_KEEP;
    c->intr = SC_INT_GPIO;
    c->period_us = SC_TICK_US;
}

int sc_write_allowed(uint16_t a, uint16_t v)
{
    if (a == SC_PWR_CONTROL) return v == SC_PWR_CONTROL_VALUE ? 0 : -1;
    if (a <= SC_STAGE_COMPLETE_INT_EN) return 0;
    if (a >= 0x080 && a <= 0x0DF) return 0;
    return -1;
}

int sc_path_allowed(const char *path, char *why, size_t len)
{
    if (!path || strcmp(path, "/dev/spidev2.0") != 0) {
        snprintf(why, len, "%s: only /dev/spidev2.0 (ECSPI3 chip select 0 = the touch strip) is allowed", path ? path : "(null)");
        return -1;
    }
    return 0;
}
