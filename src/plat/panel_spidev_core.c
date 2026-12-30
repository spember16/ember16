/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [panel612] Pure part of the 6.12 panel backend: frames, CRC, clamps, word order, XREADY gate, input events.
 * No I/O here (Mac unit tests: tools/panel612_test.sh). Layouts are src/panel.c's (EMBER16 on stock). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "panel_spidev.h"
#include "../padsense.h"
#include "../crc16x25.h"

/* ---------------- CRC / word order ---------------- */
uint16_t ps_crc16_x25(const uint8_t *b, size_t n) { return crc16x25(b, n); }   /* [netopt] by table */

void ps_swab32_buf(uint8_t *dst, const uint8_t *src, size_t n)
{
    size_t i;
    for (i = 0; i + 3 < n; i += 4) {
        const uint8_t a = src[i], b = src[i + 1], c = src[i + 2], d = src[i + 3];   /* dst may equal src */
        dst[i] = d; dst[i + 1] = c; dst[i + 2] = b; dst[i + 3] = a;
    }
}

/* ---------------- TX ---------------- */
/* mono lamp channel -> (byte, bit), dim-flag byte per channel (0 = none): src/panel.c MONO / FLAG */
static const uint8_t MONO[PS_MONO_CHANNELS][2] = {
    {99, 4}, {99, 1}, {99, 2}, {99, 3}, {99, 7}, {99, 6}, {99, 5}, {100, 4}, {100, 6}, {100, 5}, {99, 0}, {100, 1},
    {100, 0}, {100, 2}, {100, 3}, {0x62, 0}, {0x62, 1}, {0x62, 2}, {0x62, 3}, {0x62, 4}, {0x62, 5}, {0x62, 6},
    {0x62, 7}, {0x65, 3}, {0x65, 2}, {0x65, 0}, {0x61, 4}, {0x61, 5}, {0x61, 6}, {0x61, 7}, {0x61, 0}, {0x61, 1},
    {0x61, 2}, {0x61, 3}, {0x65, 1}};
static const uint8_t MONO_FLAG[PS_MONO_CHANNELS] = {
    0x6a, 0x6a, 0x6a, 0x6a, 0, 0x6a, 0x6a, 0x6b, 0x6b, 0x6b, 0x6a, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0x69, 0x69, 0x69, 0x69, 0x69, 0x69, 0x69, 0x69, 0};

#define RGB_FIRST 1                    /* pads 16..31 at 1 + 3 * (ch - 16), steps 0..15 at 0x31 + 3 * ch */
#define RGB_LAST 0x60
static int rgb_offset(int ch) { return ch >= 16 ? 1 + 3 * (ch - 16) : 0x31 + 3 * ch; }
static int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

void ps_leds_init(ps_leds_t *l, int dimmer, int hard_mute)
{
    memset(l, 0, sizeof *l);
    l->dimmer = (uint8_t)clamp(dimmer, 1, 4);
    l->hard_mute = hard_mute ? 1 : 0;
}
void ps_leds_set_rgb(ps_leds_t *l, int ch, int r, int g, int b)
{
    if (ch < 0 || ch >= PS_RGB_CHANNELS) return;
    l->rgb[ch][0] = (uint8_t)clamp(r, 0, PS_LED_MAX);
    l->rgb[ch][1] = (uint8_t)clamp(g, 0, PS_LED_MAX);
    l->rgb[ch][2] = (uint8_t)clamp(b, 0, PS_LED_MAX);
}
void ps_leds_set_mono(ps_leds_t *l, int ch, int level)
{
    if (ch < 0 || ch >= PS_MONO_CHANNELS) return;
    l->mono[ch] = (uint8_t)clamp(level, 0, 2);
}

void ps_tx_finalize(uint8_t f[PS_FRAME])
{
    int i;
    uint16_t c;
    f[PS_TX_HDR] = 0x02;
    for (i = RGB_FIRST; i <= RGB_LAST; i++) if (f[i] > PS_LED_MAX) f[i] = PS_LED_MAX;
    f[PS_TX_DIMMER] = (uint8_t)clamp(f[PS_TX_DIMMER], 1, 4);
    f[PS_TX_HARDMUTE] &= 1;            /* only the known bit */
    f[PS_TX_STANDBY] = 0;              /* bit 0 = the MCU cuts the power; no other bit is known: the whole byte stays 0 */
    f[PS_TX_SYNC] = 0xaa;
    c = ps_crc16_x25(f, PS_CRC_LEN);
    f[124] = (uint8_t)c; f[125] = (uint8_t)(c >> 8);
}

void ps_tx_build(const ps_leds_t *l, uint8_t f[PS_FRAME])
{
    int ch;
    memset(f, 0, PS_FRAME);
    for (ch = 0; ch < PS_RGB_CHANNELS; ch++) {
        const int o = rgb_offset(ch);
        f[o] = l->rgb[ch][0]; f[o + 1] = l->rgb[ch][1]; f[o + 2] = l->rgb[ch][2];
    }
    for (ch = 0; ch < PS_MONO_CHANNELS; ch++) {
        const uint8_t bit = (uint8_t)(1u << MONO[ch][1]);
        if (l->mono[ch]) f[MONO[ch][0]] |= bit;
        if (l->mono[ch] == 1 && MONO_FLAG[ch]) f[MONO_FLAG[ch]] |= bit;   /* flag set = dim */
    }
    f[PS_TX_DIMMER] = l->dimmer;
    f[PS_TX_HARDMUTE] = l->hard_mute ? 1 : 0;
    ps_tx_finalize(f);
}

enum { TXC_OK = 0, TXC_HDR, TXC_STANDBY, TXC_LED, TXC_DIMMER, TXC_SYNC, TXC_CRC, TXC_UNKNOWN };
int ps_tx_check(const uint8_t f[PS_FRAME])
{
    int i, zero = 1;
    for (i = 0; i < PS_FRAME; i++) if (f[i]) { zero = 0; break; }
    if (zero) return TXC_OK;
    if (f[PS_TX_STANDBY] != 0) return TXC_STANDBY;     /* first: the one that cuts the power */
    if (f[PS_TX_HDR] != 0x02) return TXC_HDR;
    for (i = RGB_FIRST; i <= RGB_LAST; i++) if (f[i] > PS_LED_MAX) return TXC_LED;
    if (f[PS_TX_DIMMER] < 1 || f[PS_TX_DIMMER] > 4) return TXC_DIMMER;
    if (f[PS_TX_SYNC] != 0xaa) return TXC_SYNC;
    if ((f[PS_TX_HARDMUTE] & ~1) != 0) return TXC_UNKNOWN;
    for (i = 0x68; i < 124; i++) {     /* bytes nobody has mapped stay 0 */
        if (i == 0x69 || i == 0x6a || i == 0x6b || i == PS_TX_DIMMER || i == PS_TX_SYNC) continue;
        if (f[i]) return TXC_UNKNOWN;
    }
    if (f[126] || f[127]) return TXC_UNKNOWN;
    if (ps_crc16_x25(f, PS_CRC_LEN) != (uint16_t)(f[124] | f[125] << 8)) return TXC_CRC;
    return TXC_OK;
}
/* [ember16-612] the app's standby (src/panel.c panel_request_standby, the only writer of 0x67, magic-guarded): a frame
 * with 0x67 == 0x01 passes only when the device was armed with PS_STANDBY_MAGIC; every other rule of ps_tx_check
 * still holds (checked on a copy with 0x67 cleared and the CRC resealed, then the real CRC). */
int ps_tx_check_armed(const uint8_t f[PS_FRAME], int armed)
{
    uint8_t c[PS_FRAME];
    uint16_t crc;
    int r;
    if (f[PS_TX_STANDBY] == 0 || !armed) return ps_tx_check(f);
    if (f[PS_TX_STANDBY] != 0x01) return TXC_STANDBY;
    memcpy(c, f, PS_FRAME);
    c[PS_TX_STANDBY] = 0;
    crc = ps_crc16_x25(c, PS_CRC_LEN);
    c[124] = (uint8_t)crc; c[125] = (uint8_t)(crc >> 8);
    r = ps_tx_check(c);
    if (r != TXC_OK) return r;
    if (ps_crc16_x25(f, PS_CRC_LEN) != (uint16_t)(f[124] | f[125] << 8)) return TXC_CRC;
    return TXC_OK;
}
const char *ps_tx_check_str(int code)
{
    static const char *s[] = {"ok", "header not 0x02", "standby byte 0x67 not 0 (POWER CUT)", "LED byte > 74",
                              "dimmer not 1..4", "sync 0x77 not 0xAA", "CRC wrong", "unmapped byte not 0"};
    return code >= 0 && code <= TXC_UNKNOWN ? s[code] : "?";
}

/* ---------------- RX ---------------- */
int ps_rx_check(const uint8_t f[PS_FRAME])
{
    int i, z = 1, ff = 1;
    for (i = 0; i < PS_FRAME; i++) { if (f[i] != 0) z = 0; if (f[i] != 0xff) ff = 0; }
    if (z) return PS_RX_ZERO;
    if (ff) return PS_RX_ALL_FF;
    if (f[0] != 0x01) return PS_RX_BAD_HDR;
    if (ps_crc16_x25(f, PS_CRC_LEN) != (uint16_t)(f[124] | f[125] << 8)) return PS_RX_BAD_CRC;
    return PS_RX_OK;
}
const char *ps_rx_check_str(int code)
{
    static const char *s[] = {"ok", "all 0x00", "all 0xFF", "header not 0x01", "CRC wrong"};
    return code >= 0 && code <= PS_RX_BAD_CRC ? s[code] : "?";
}

/* the whole frame as one bit stream moved by `bits` (> 0: towards byte 0, i.e. drop leading bits) */
static void bitshift(uint8_t *dst, const uint8_t *src, int bits)
{
    int i;
    for (i = 0; i < PS_FRAME; i++) {
        const int a = i * 8 + bits;                       /* source bit index of dst bit 0 of byte i */
        int k;
        uint8_t v = 0;
        for (k = 0; k < 8; k++) {
            const int b = a + k;
            const int bit = b >= 0 && b < PS_FRAME * 8 ? (src[b >> 3] >> (7 - (b & 7))) & 1 : 0;
            v = (uint8_t)(v << 1 | bit);
        }
        dst[i] = v;
    }
}

int ps_rx_diagnose(const uint8_t f[PS_FRAME], char *out, size_t len)
{
    uint8_t v[2][PS_FRAME], t[PS_FRAME];
    int s, k, c = ps_rx_check(f);
    static const char *vn[2] = {"as read", "with every 32-bit word byte-reversed"};
    if (c == PS_RX_OK) { snprintf(out, len, "frame ok"); return 0; }
    if (c == PS_RX_ZERO) { snprintf(out, len, "all 0x00: MISO held low, the chip select does not reach the MCU, or the MCU is not answering (XREADY?)"); return 1; }
    if (c == PS_RX_ALL_FF) { snprintf(out, len, "all 0xFF: MISO floating / pulled up: wrong MISO pad, CS not reaching the MCU, or the MCU is off"); return 1; }
    memcpy(v[0], f, PS_FRAME);
    ps_swab32_buf(v[1], f, PS_FRAME);
    if (ps_rx_check(v[1]) == PS_RX_OK) {
        snprintf(out, len, "valid once every 32-bit word is byte-reversed: word order wrong (bpw 32 needs the swap, bpw 8 must not have it): flip --swap");
        return 1;
    }
    for (s = 0; s < 2; s++)
        for (k = 1; k < PS_FRAME; k++) {               /* frame starts k bytes late or early */
            int i;
            for (i = 0; i < PS_FRAME; i++) t[i] = v[s][(i + k) % PS_FRAME];
            if (ps_rx_check(t) == PS_RX_OK) {
                snprintf(out, len, "valid when rotated by %d bytes (%s): the MCU's frame is not aligned to our transfer (XREADY gate / chip select framing)", k, vn[s]);
                return 1;
            }
        }
    for (s = 0; s < 2; s++)
        for (k = -2; k <= 2; k++) {
            if (!k) continue;
            bitshift(t, v[s], k);
            if (ps_rx_check(t) == PS_RX_OK) {
                snprintf(out, len, "valid when shifted by %d bit(s) (%s): clock phase / polarity wrong: try another --mode (stock = 1)", k, vn[s]);
                return 1;
            }
        }
    snprintf(out, len, "%s; no known pattern (word order, byte offset, 1-2 bit shift) explains it: noise, wrong speed or a different protocol",
             ps_rx_check_str(c));
    return 0;
}

/* button id -> (RX byte, bit): src/panel.c BTN */
static const struct { const char *name; uint8_t byte, bit; } BTN[PS_BUTTONS] = {
    {"selector", 1, 1}, {"back", 1, 2}, {"home", 1, 3}, {"track", 1, 4}, {"mute", 1, 5}, {"slice", 1, 6}, {"scale", 1, 7},
    {"shift", 2, 0}, {"rec", 2, 1}, {"stop", 2, 2}, {"play", 2, 3}, {"hold", 2, 4}, {"mode", 2, 5}, {"scene", 2, 6},
    {"pattern", 2, 7},
    {"step1", 3, 0}, {"step2", 3, 1}, {"step3", 3, 2}, {"step4", 3, 3}, {"step5", 3, 4}, {"step6", 3, 5}, {"step7", 3, 6},
    {"step8", 3, 7}, {"step9", 4, 0}, {"step10", 4, 1}, {"step11", 4, 2}, {"step12", 4, 3}, {"step13", 4, 4},
    {"step14", 4, 5}, {"step15", 4, 6}, {"step16", 4, 7},
    {"bar1", 5, 0}, {"bar2", 5, 1}, {"bar3", 5, 2}, {"bar4", 5, 3}, {"power", 5, 4}, {"active", 5, 5}, {"usb_stop", 5, 6},
};
#define BTN_POWER 35
const char *ps_button_name(int id) { return id >= 0 && id < PS_BUTTONS ? BTN[id].name : "?"; }
int ps_button_id(const char *name)
{
    int i;
    for (i = 0; i < PS_BUTTONS; i++) if (!strcmp(BTN[i].name, name)) return i;
    return -1;
}

static int be16(const uint8_t *p) { return p[0] << 8 | p[1]; }

void ps_rx_decode(const uint8_t f[PS_FRAME], ps_rx_t *r)
{
    int i;
    memset(r, 0, sizeof *r);
    memcpy(r->raw_btn, f + 1, 5);
    for (i = 0; i < PS_BUTTONS; i++) {
        int v = (f[BTN[i].byte] >> BTN[i].bit) & 1;
        if (i == BTN_POWER) v = !v;    /* power key active low (sp16-atlas, docs/ATLAS_COMPARE.md 1): UNCONFIRMED */
        r->buttons[i] = (uint8_t)v;
    }
    for (i = 0; i < 16; i++) {
        r->pad_pressure[i] = (uint16_t)be16(f + 0x06 + 2 * i);
        r->pad_contact[i] = (uint16_t)be16(f + 0x3f + 2 * i);
    }
    for (i = 0; i < 3; i++) r->pots[i] = (uint16_t)be16(f + 38 + 2 * i);
    r->touch_x = (uint16_t)be16(f + 0x2c);
    r->touch_y = (uint16_t)be16(f + 0x2e);
    for (i = 0; i < PS_ENCODERS; i++) r->enc[i] = (int16_t)be16(f + 48 + 2 * i);
}

/* ---------------- touch screen ---------------- */
/* A port of juce/app/TouchCal.h (Calibration / plausible / Filter), same numbers; tools/panel612_tcal_diff.cpp
 * feeds both the same raw streams and compares every event. */
void ps_tcal_default(ps_tcal_t *c)
{
    static const int unit[4][2] = {{937, 103}, {47, 88}, {937, 876}, {57, 832}};   /* the unit's userTouchCalibration.xml */
    static const int tgt[4][2] = {{40, 29}, {760, 29}, {40, 434}, {760, 434}};
    memcpy(c->raw, unit, sizeof unit);
    memcpy(c->target, tgt, sizeof tgt);
    c->from = "built-in unit values";
}

int ps_tcal_usable(const int r[4][2])
{
    double l, rt, t, b;
    if (!(r[0][0] > 0x200 && r[0][1] < 0x200 && r[1][0] < 0x200 && r[1][1] < 0x200 && r[2][0] > 0x200 && r[2][1] > 0x200 &&
          r[3][0] < 0x200 && r[3][1] > 0x200)) return 0;                         /* stock's corner check */
    if (abs(r[0][0] - r[2][0]) > 120 || abs(r[1][0] - r[3][0]) > 120 || abs(r[0][1] - r[1][1]) > 120 || abs(r[2][1] - r[3][1]) > 120)
        return 0;                                                                /* [calcheck] a rectangle */
    l = (r[0][0] + r[2][0]) / 2.0; rt = (r[1][0] + r[3][0]) / 2.0; t = (r[0][1] + r[1][1]) / 2.0; b = (r[2][1] + r[3][1]) / 2.0;
    return l - rt >= 600 && b - t >= 500;
}

/* the integer value of attribute `name` ("NAME=\"123\"" or 'NAME='123''), -1 when missing / not a number */
static int xml_int_attr(const char *text, const char *name)
{
    const size_t n = strlen(name);
    const char *p = text;
    while ((p = strstr(p, name)) != NULL) {
        const char *q = p + n;
        const int word = p == text || !(p[-1] == '_' || (p[-1] >= 'A' && p[-1] <= 'Z') || (p[-1] >= '0' && p[-1] <= '9'));
        p = q;
        if (!word) continue;
        while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
        if (*q != '=') continue;
        q++;
        while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
        if (*q != '"' && *q != '\'') continue;
        {
            const char quote = *q++;
            char *end;
            const long v = strtol(q, &end, 10);
            if (end == q || *end != quote || v < 0 || v > 100000) return -1;
            return (int)v;
        }
    }
    return -1;
}

int ps_tcal_parse_xml(ps_tcal_t *c, const char *text)
{
    int r[4][2], i;
    char name[32];
    if (!text || !strstr(text, "TouchCalibrationData")) return -1;
    for (i = 0; i < 4; i++) {
        snprintf(name, sizeof name, "CALIB_VALUE_TOUCH_X%d", i); r[i][0] = xml_int_attr(text, name);
        snprintf(name, sizeof name, "CALIB_VALUE_TOUCH_Y%d", i); r[i][1] = xml_int_attr(text, name);
        if (r[i][0] < 0 || r[i][0] > 1023 || r[i][1] < 0 || r[i][1] > 1023) return -2;   /* stock drops > 1023 */
    }
    if (!ps_tcal_usable((const int (*)[2])r)) return -3;
    memcpy(c->raw, r, sizeof r);
    c->from = "file";
    return 0;
}

static double tc_left(const ps_tcal_t *c) { return (c->raw[0][0] + c->raw[2][0]) / 2.0; }
static double tc_right(const ps_tcal_t *c) { return (c->raw[1][0] + c->raw[3][0]) / 2.0; }
static double tc_top(const ps_tcal_t *c) { return (c->raw[0][1] + c->raw[1][1]) / 2.0; }
static double tc_bottom(const ps_tcal_t *c) { return (c->raw[2][1] + c->raw[3][1]) / 2.0; }

void ps_tcal_map(const ps_tcal_t *c, int rx, int ry, int *x, int *y)
{
    const double tl = (c->target[0][0] + c->target[2][0]) / 2.0, tr = (c->target[1][0] + c->target[3][0]) / 2.0;
    const double tt = (c->target[0][1] + c->target[1][1]) / 2.0, tb = (c->target[2][1] + c->target[3][1]) / 2.0;
    const double sx = (tr - tl) / (tc_right(c) - tc_left(c)), sy = (tb - tt) / (tc_bottom(c) - tc_top(c));
    *x = clamp((int)lround(tl + (rx - tc_left(c)) * sx), 0, 799);
    *y = clamp((int)lround(tt + (ry - tc_top(c)) * sy), 0, 479);
}

int ps_tcal_in_box(const ps_tcal_t *c, int rx, int ry)
{
    const double tl = (c->target[0][0] + c->target[2][0]) / 2.0, tr = (c->target[1][0] + c->target[3][0]) / 2.0;
    const double tt = (c->target[0][1] + c->target[1][1]) / 2.0, tb = (c->target[2][1] + c->target[3][1]) / 2.0;
    const double l = tc_left(c), r = tc_right(c), t = tc_top(c), b = tc_bottom(c);
    const double mx = 22.0 * fabs((r - l) / (tr - tl)), my = 22.0 * fabs((b - t) / (tb - tt));
    const double x0 = (l < r ? l : r) - mx, x1 = (l > r ? l : r) + mx, y0 = (t < b ? t : b) - my, y1 = (t > b ? t : b) + my;
    return rx >= x0 && rx <= x1 && ry >= y0 && ry <= y1;
}

int ps_touch_plausible(int rx, int ry) { return rx >= 10 && rx <= 1000 && ry >= 10 && ry <= 1000; }

void ps_touch_init(ps_touch_t *t) { memset(t, 0, sizeof *t); }

#define TOUCH_JITTER 16                /* raw, frame to frame, for the DOWN test */
#define TOUCH_JUMP_MAX 48              /* held: a one-frame spike larger than this is skipped */
#define TOUCH_RELEASE_FRAMES 2
int ps_touch_feed(ps_touch_t *t, const ps_tcal_t *c, int rx, int ry)
{
    const int contact = ps_touch_plausible(rx, ry) && ps_tcal_in_box(c, rx, ry);
    const int stable = abs(rx - t->last_x) <= TOUCH_JITTER && abs(ry - t->last_y) <= TOUCH_JITTER;
    int x, y;
    t->last_x = rx; t->last_y = ry;
    t->history = (t->history << 1) | (stable && contact ? 1u : 0u);
    if (!t->touching) {
        if ((t->history & 0xf) != 0xf) return PS_TOUCH_NONE;
        t->touching = 1; t->outside = 0; t->skipped = 0; t->good_x = rx; t->good_y = ry;
        ps_tcal_map(c, rx, ry, &t->at_x, &t->at_y);
        return PS_TOUCH_DOWN;
    }
    if (!contact) {
        if (++t->outside < TOUCH_RELEASE_FRAMES) return PS_TOUCH_NONE;
        t->touching = 0; t->history = 0; t->outside = 0;
        return PS_TOUCH_UP;
    }
    t->outside = 0;
    if (!t->skipped && (abs(rx - t->good_x) > TOUCH_JUMP_MAX || abs(ry - t->good_y) > TOUCH_JUMP_MAX)) { t->skipped = 1; return PS_TOUCH_NONE; }
    t->skipped = 0; t->good_x = rx; t->good_y = ry;
    ps_tcal_map(c, rx, ry, &x, &y);
    if (x == t->at_x && y == t->at_y) return PS_TOUCH_NONE;
    t->at_x = x; t->at_y = y;
    return PS_TOUCH_MOVE;
}

/* ---------------- input events ---------------- */
typedef struct { padsense_t s[16]; padsense_cfg_t cfg[16]; } pads_t;

void ps_input_init(ps_input_t *in)
{
    pads_t *p = calloc(1, sizeof *p);
    int i;
    memset(in, 0, sizeof *in);
    if (p) for (i = 0; i < 16; i++) { p->cfg[i].calib = 242; p->cfg[i].curve = 0; p->cfg[i].threshold = 5; p->cfg[i].sensitivity = 5; }
    in->pads = p;                      /* EMBER16's defaults (src/panel.c g_pcfg) */
    ps_tcal_default(&in->tcal);
    ps_touch_init(&in->touch);
}
void ps_input_free(ps_input_t *in) { free(in->pads); in->pads = NULL; }

#define PUSH(...) do { if (n < max) { ps_event_t e_ = {__VA_ARGS__, 0, 0}; ev[n++] = e_; } } while (0)
int ps_input_frame(ps_input_t *in, const ps_rx_t *r, ps_event_t *ev, int max)
{
    int n = 0, i;
    pads_t *p = in->pads;
    if (p)
        for (i = 0; i < 16; i++) {
            int val;
            if (padsense_frame(&p->s[i], &p->cfg[i], r->pad_pressure[i], r->pad_contact[i], &val))
                PUSH(PS_EV_PAD, i, p->s[i].on, p->s[i].on ? padsense_velocity(val) : 0, val);
        }
    if (!in->have) {                   /* baseline: buttons held, knob counters and pots as they are */
        for (i = 0; i < 3; i++) in->pot_rep[i] = r->pots[i];
        in->prev = *r;
        in->have = 1;
        return n;
    }
    for (i = 0; i < PS_BUTTONS; i++)
        if (r->buttons[i] != in->prev.buttons[i]) PUSH(PS_EV_BTN, i, r->buttons[i], 0, 0);
    for (i = 0; i < PS_ENCODERS; i++) {
        const int d = (int16_t)(uint16_t)(r->enc[i] - in->prev.enc[i]);
        if (d) PUSH(PS_EV_ENC, i, 0, d, 0);
    }
    {   /* raw 10-bit readings through stock's pipeline: idle (~4,3) is never a touch */
        const int t = ps_touch_feed(&in->touch, &in->tcal, r->touch_x, r->touch_y);
        if (t != PS_TOUCH_NONE && n < max) {
            ps_event_t e;
            memset(&e, 0, sizeof e);
            e.type = PS_EV_TOUCH;
            e.down = t == PS_TOUCH_DOWN ? 1 : t == PS_TOUCH_MOVE ? 2 : 0;
            e.value = in->touch.at_x; e.value2 = in->touch.at_y;   /* UP: the last position, as TouchCal.h */
            e.raw_x = r->touch_x; e.raw_y = r->touch_y;
            ev[n++] = e;
        }
    }
    for (i = 0; i < 3; i++) {
        const int d = (int)r->pots[i] - in->pot_rep[i];
        if (d >= 8 || d <= -8) { in->pot_rep[i] = r->pots[i]; PUSH(PS_EV_POT, i, 0, r->pots[i], 0); }
    }
    in->prev = *r;
    return n;
}

int ps_event_str(const ps_event_t *e, char *out, size_t len)
{
    static const char *pot[3] = {"pot0(38)", "pot1-phones(40)", "pot2-hpcutoff(42)"};
    switch (e->type) {
    case PS_EV_BTN: return snprintf(out, len, "button %-9s %s", ps_button_name(e->id), e->down ? "DOWN" : "up");
    case PS_EV_PAD:
        return e->down ? snprintf(out, len, "pad %2d DOWN velocity %3d (value %d)", e->id + 1, e->value, e->value2)
                       : snprintf(out, len, "pad %2d up", e->id + 1);
    case PS_EV_ENC: return snprintf(out, len, "encoder %d (%s) %+d", e->id, e->id == 0 ? "selector" : "knob", e->value);
    case PS_EV_TOUCH:
        return snprintf(out, len, "touch %s x %d y %d (raw %d,%d)", e->down == 1 ? "DOWN" : e->down == 2 ? "move" : "up",
                        e->value, e->value2, e->raw_x, e->raw_y);
    case PS_EV_POT: return snprintf(out, len, "%s %d", e->id >= 0 && e->id < 3 ? pot[e->id] : "pot?", e->value);
    }
    return snprintf(out, len, "?");
}

/* ---------------- XREADY gate ---------------- */
void ps_gate_init(ps_gate_t *g) { memset(g, 0, sizeof *g); g->last = 1; }
void ps_gate_prime(ps_gate_t *g, int level) { g->last = !level; }

/* subucom_spi_thread, CONFIG_SPI_RETRY_TRANSFER branch: read; toggled -> transfer; else udelay(100), retryCnt++,
 * retryCnt > 10 -> give the tick up (11 reads, 11 delays at most) */
int ps_gate_tick(ps_gate_t *g, int (*read_level)(void *), void (*delay_us)(void *, int), void *ctx)
{
    int tries = 0;
    g->ticks++;
    for (;;) {
        const int v = read_level(ctx);
        if (v < 0) return -1;
        if (v != g->last) { g->last = v; g->xfers++; g->retries += tries; g->skip_run = 0; return 1; }
        delay_us(ctx, 100);
        if (++tries > 10) {
            g->retries += tries;
            if (g->kick_after > 0 && ++g->skip_run >= g->kick_after) {   /* [panelfix] no toggle for a while: kick */
                g->skip_run = 0;
                g->last = v;           /* the MCU's answer to this exchange is the next toggle away from v */
                g->kicks++; g->xfers++;
                return 2;
            }
            g->skips++;
            return 0;
        }
    }
}

int ps_gate_dead(const ps_gate_t *g, long kick_good) { return g->ticks >= 200 && g->xfers - g->kicks <= 1 && kick_good >= 20; }

/* ---------------- [panelfix] tick scheduler ---------------- */
void ps_sched_init(ps_sched_t *s, int period_us, int min_gap_us)
{
    memset(s, 0, sizeof *s);
    s->period_ns = (long long)period_us * 1000LL;
    s->min_gap_ns = min_gap_us > 0 ? (long long)min_gap_us * 1000LL : 0;
}
long long ps_sched_start(ps_sched_t *s, long long now_ns)
{
    const long long per = s->period_ns;
    if (!s->next_ns) s->next_ns = now_ns;
    s->next_ns += per;
    if (now_ns > s->next_ns + per) { s->resyncs++; s->next_ns = now_ns; }   /* late by > a tick: resync, no burst */
    if (s->min_gap_ns && s->last_end_ns) {
        const long long earliest = s->last_end_ns + s->min_gap_ns;
        if (s->next_ns < earliest) { s->slips++; s->next_ns = earliest; }   /* re-base the grid: never back to back */
    }
    return s->next_ns;
}
void ps_sched_done(ps_sched_t *s, long long end_ns) { s->last_end_ns = end_ns; }

/* ---------------- [panelfix] tick ring ---------------- */
void ps_ring_add(ps_ring_t *g, const ps_tickrec_t *t) { g->r[g->n % PS_RING] = *t; g->n++; }
int ps_ring_str(const ps_ring_t *g, int last, char *out, size_t len)
{
    static const char *K[] = {"ok", "00", "FF", "hdr", "crc"};
    long i, from;
    size_t o = 0;
    int mingap = -1, changes = 0, w;
    if (len) out[0] = 0;
    if (last > PS_RING) last = PS_RING;
    if (last > g->n) last = (int)g->n;
    from = g->n - last;
    for (i = from; i < g->n; i++) {
        const ps_tickrec_t *t = &g->r[i % PS_RING];
        if (t->gap_us >= 0 && (mingap < 0 || t->gap_us < mingap)) mingap = t->gap_us;
        changes += t->tx_changed;
        w = snprintf(out + o, o < len ? len - o : 0, "%s%.1f/%.1f/%.1f %s%s%s", i == from ? "" : " ", t->late_us / 1e3,
                     t->gap_us < 0 ? -1.0 : t->gap_us / 1e3, t->xfer_us / 1e3, t->kind < 0 ? "skip" : t->kind <= 4 ? K[(int)t->kind] : "?",
                     t->kicked ? "!" : "", t->tx_changed ? "*" : "");
        if (w > 0) o += (size_t)w;
    }
    w = snprintf(out + o, o < len ? len - o : 0, " | min gap %.2f ms, TX changes %d of %d ticks", mingap < 0 ? -1.0 : mingap / 1e3, changes, last);
    if (w > 0) o += (size_t)w;
    return (int)o;
}

/* ---------------- [panelfix] EMBER16-like TX patterns ---------------- */
static const char *PAT_NAMES[PS_PAT_COUNT] = {"none", "ember", "walk", "blink", "random", "mono"};
int ps_pattern_id(const char *name)
{
    int i;
    for (i = 0; i < PS_PAT_COUNT; i++) if (name && !strcmp(name, PAT_NAMES[i])) return i;
    return -1;
}
const char *ps_pattern_name(int id) { return id >= 0 && id < PS_PAT_COUNT ? PAT_NAMES[id] : "?"; }
static unsigned pat_rand(unsigned *x) { *x = *x * 1103515245u + 12345u; return (*x >> 16) & 0x7fff; }
void ps_pattern_frame(int pat, long step, int dimmer, int hard_mute, int level, uint8_t f[PS_FRAME])
{
    ps_leds_t l;
    int ch;
    const int lv = clamp(level, 0, PS_LED_MAX);
    ps_leds_init(&l, dimmer, hard_mute);
    switch (pat) {
    case PS_PAT_EMBER: {
        static const uint8_t trk[8][3] = {{60, 20, 0}, {0, 40, 60}, {50, 0, 50}, {0, 60, 10}, {60, 50, 0}, {10, 10, 60},
                                          {60, 0, 10}, {30, 60, 60}};
        static const uint8_t lit[16] = {1, 0, 1, 0, 1, 0, 0, 1, 1, 0, 1, 0, 1, 0, 1, 1};
        const int ph = (int)(step % 16), beat = ph % 4 == 0;
        for (ch = 0; ch < 16; ch++) {                    /* step keys: lit steps orange, the playhead white */
            if (ch == ph) ps_leds_set_rgb(&l, ch, 74, 74, 74);
            else if (lit[ch]) ps_leds_set_rgb(&l, ch, 40, 12, 0);
        }
        for (ch = 0; ch < 8; ch++) {                     /* pads 1..8 coloured per track, a hit flashes full */
            const int hit = lit[ph] && ((ph + ch) % 4 == 0);
            ps_leds_set_rgb(&l, 16 + ch, hit ? 74 : trk[ch][0] / 3, hit ? 74 : trk[ch][1] / 3, hit ? 74 : trk[ch][2] / 3);
        }
        for (ch = 0; ch < PS_MONO_CHANNELS; ch++)        /* mono lamps: a few full, the rest dim, beat lamps blink */
            ps_leds_set_mono(&l, ch, ch % 5 == 0 ? 2 : ch % 3 == 0 ? (beat ? 2 : 1) : ch % 7 == 1 ? (beat ? 1 : 0) : 1);
        break;
    }
    case PS_PAT_WALK: ps_leds_set_rgb(&l, 16 + (int)(step % 16), lv, lv / 2, 0); break;
    case PS_PAT_BLINK:
        if (step % 2 == 0) {
            for (ch = 0; ch < PS_RGB_CHANNELS; ch++) ps_leds_set_rgb(&l, ch, lv, lv, lv);
            for (ch = 0; ch < PS_MONO_CHANNELS; ch++) ps_leds_set_mono(&l, ch, 2);
        }
        break;
    case PS_PAT_RANDOM: {
        unsigned x = (unsigned)step * 2654435761u + 1u;
        for (ch = 0; ch < PS_RGB_CHANNELS; ch++)
            ps_leds_set_rgb(&l, ch, (int)(pat_rand(&x) % (unsigned)(lv + 1)), (int)(pat_rand(&x) % (unsigned)(lv + 1)),
                            (int)(pat_rand(&x) % (unsigned)(lv + 1)));
        for (ch = 0; ch < PS_MONO_CHANNELS; ch++) ps_leds_set_mono(&l, ch, (int)(pat_rand(&x) % 3));
        break;
    }
    case PS_PAT_MONO:
        for (ch = 0; ch < PS_MONO_CHANNELS; ch++) ps_leds_set_mono(&l, ch, (int)((step + ch) % 3));
        break;
    default: break;
    }
    ps_tx_build(&l, f);
}

/* ---------------- chip select modes ---------------- */
int ps_cs_mode_id(const char *name)
{
    if (!name) return -1;
    if (!strcmp(name, "hw")) return PS_CS_HW;
    if (!strcmp(name, "split") || !strcmp(name, "word")) return PS_CS_SPLIT;
    if (!strcmp(name, "frame")) return PS_CS_FRAME;
    return -1;
}

const char *ps_cs_mode_name(int mode)
{
    return mode == PS_CS_HW ? "hw" : mode == PS_CS_SPLIT ? "split" : mode == PS_CS_FRAME ? "frame" : "?";
}

/* ---------------- load figures (pure parsers) ---------------- */
static int is_digit(char c) { return c >= '0' && c <= '9'; }

long long ps_irq_count(const char *text, const char *match, long long *per_cpu, int max_cpu)
{
    const char *line = text;
    long long total = -1;
    int ncpu = 0, i;
    if (!text || !match || !*match) return -1;
    if (per_cpu) for (i = 0; i < max_cpu; i++) per_cpu[i] = 0;
    {   /* header: "           CPU0       CPU1 ..." */
        const char *e = strchr(text, '\n'), *q = text;
        if (!e) e = text + strlen(text);
        while ((q = strstr(q, "CPU")) && q < e) { ncpu++; q += 3; }
        line = *e ? e + 1 : e;
    }
    while (*line) {
        const char *e = strchr(line, '\n'), *q = line;
        size_t n;
        char buf[512];
        if (!e) e = line + strlen(line);
        n = (size_t)(e - line);
        if (n >= sizeof buf) n = sizeof buf - 1;
        memcpy(buf, line, n);
        buf[n] = 0;
        if (strstr(buf, match)) {
            q = strchr(buf, ':');
            if (q) {
                long long sum = 0;
                int c = 0;
                q++;
                while (c < ncpu) {     /* one count per CPU column, then the chip / hwirq / name text */
                    char *end;
                    long long v;
                    while (*q == ' ' || *q == '\t') q++;
                    if (!is_digit(*q)) break;
                    v = strtoll(q, &end, 10);
                    if (end == q) break;
                    sum += v;
                    if (per_cpu && c < max_cpu) per_cpu[c] += v;
                    c++;
                    q = end;
                }
                if (c > 0) total = (total < 0 ? 0 : total) + sum;
            }
        }
        line = *e ? e + 1 : e;
    }
    return total;
}

long long ps_stat_cpu_ticks(const char *stat_text)
{
    const char *q = stat_text ? strrchr(stat_text, ')') : NULL;   /* the comm may hold spaces and ')' */
    long long ut = -1, st = -1;
    int field = 2;                     /* ')' ends field 2; utime = field 14, stime = field 15 */
    if (!q) return -1;
    q++;
    while (*q && field < 15) {
        char *end;
        while (*q == ' ') q++;
        if (!*q) break;
        field++;
        if (field == 14 || field == 15) {
            const long long v = strtoll(q, &end, 10);
            if (end == q) return -1;
            if (field == 14) ut = v; else st = v;
            q = end;
        } else {
            while (*q && *q != ' ') q++;
        }
    }
    return ut >= 0 && st >= 0 ? ut + st : -1;
}

int ps_proc_stat_cpu(const char *text, int cpu, long long v[8])
{
    char want[16];
    const char *line = text;
    int i;
    if (!text) return -1;
    if (cpu < 0) snprintf(want, sizeof want, "cpu "); else snprintf(want, sizeof want, "cpu%d ", cpu);
    while (*line) {
        const char *e = strchr(line, '\n');
        if (!e) e = line + strlen(line);
        if (!strncmp(line, want, strlen(want))) {
            const char *q = line + strlen(want);
            for (i = 0; i < 8; i++) {
                char *end;
                while (*q == ' ') q++;
                v[i] = strtoll(q, &end, 10);
                if (end == q) { for (; i < 8; i++) v[i] = 0; break; }
                q = end;
            }
            return 0;
        }
        line = *e ? e + 1 : e;
    }
    return -1;
}

/* ---------------- device path rule ---------------- */
int ps_path_allowed(const char *path, char *why, size_t len)
{
    unsigned bus, cs;
    char extra;
    if (!path || strncmp(path, "/dev/spidev", 11) != 0) { snprintf(why, len, "not /dev/spidevB.C"); return -1; }
    if (sscanf(path + 11, "%u.%u%c", &bus, &cs, &extra) != 2) { snprintf(why, len, "not /dev/spidevB.C"); return -1; }
    if (cs == 0) { snprintf(why, len, "chip select 0 is the updater MCU / flash side: NEVER opened (ZERO-FLASH)"); return -1; }
    if (cs != 1) { snprintf(why, len, "only chip select 1 (the panel MCU) is allowed"); return -1; }
    return 0;
}

/* ---------------- link: one tick of the exchange ([panelstab], panel_spidev.h) ---------------- */
static int all_zero(const uint8_t f[PS_FRAME])
{
    int i;
    for (i = 0; i < PS_FRAME; i++) if (f[i]) return 0;
    return 1;
}

void ps_txbox_init(ps_txbox_t *b, int dimmer, int hard_mute)
{
    ps_leds_t l;
    memset(b, 0, sizeof *b);
    ps_leds_init(&l, dimmer, hard_mute);
    ps_tx_build(&l, b->f);             /* valid from the very first tick: header, sync, dimmer, CRC */
}

int ps_txbox_offer(ps_txbox_t *b, const uint8_t f[PS_FRAME])
{
    int c;
    if (all_zero(f) && !b->allow_zero) c = -1;
    else c = ps_tx_check_armed(f, b->armed);
    if (c != 0) { b->refused++; b->last_refusal = c; return c; }
    memcpy(b->f, f, PS_FRAME);
    b->accepted++;
    return 0;
}

void ps_link_init(ps_link_t *L) { memset(L, 0, sizeof *L); L->last_kind = -1; }

int ps_link_step(ps_link_t *L, const uint8_t tx[PS_FRAME], int armed, int allow_zero, ps_xfer_fn fn, void *ctx,
                 long long now_ns, uint8_t rx_out[PS_FRAME], ps_link_note_t *note)
{
    uint8_t rx[PS_FRAME];
    int r, c;
    if (note) memset(note, 0, sizeof *note);
    L->ticks++;
    if ((all_zero(tx) && !allow_zero) || (!all_zero(tx) && ps_tx_check_armed(tx, armed) != 0)) { L->refused++; return -3; }
    r = fn(ctx, tx, rx);
    if (r < 0) { L->errors++; return r; }
    if (r == 0) { L->skipped++; return 0; }
    L->xfers++;
    c = ps_rx_check(rx);
    L->last_kind = c;
    memcpy(L->last_rx, rx, PS_FRAME);
    switch (c) {
    case PS_RX_OK: L->ok++; break;
    case PS_RX_ZERO: L->zero++; break;
    case PS_RX_ALL_FF: L->ff++; break;
    case PS_RX_BAD_HDR: L->hdr++; break;
    default: L->crc++; break;
    }
    if (c != PS_RX_OK) {               /* dropped: the decoder never sees it, input state stays as it was */
        if (L->run == 0) { L->run_start_ns = now_ns; L->run_kind = c; L->run_zero = 0; }
        L->run++;
        if (c == PS_RX_ZERO) L->run_zero++;
        if (L->run == PS_BLOCK_MIN && note) { note->started = 1; note->start_ns = L->run_start_ns; note->kind = L->run_kind; }
        return 0;
    }
    if (L->run >= PS_BLOCK_MIN) {
        const long long len = now_ns - L->run_start_ns;
        L->blocks++;
        L->block_frames += L->run;
        L->block_ns_sum += len;
        if (len > L->block_ns_max) L->block_ns_max = len;
        if (note) {
            note->ended = 1; note->start_ns = L->run_start_ns; note->len_ns = len;
            note->frames = L->run; note->zero = L->run_zero; note->kind = L->run_kind;
        }
    } else if (L->run > 0) L->glitches++;
    L->run = 0;
    memcpy(L->last_good, rx, PS_FRAME);
    L->have_good = 1;
    memcpy(rx_out, rx, PS_FRAME);
    return 1;
}

int ps_link_str(const ps_link_t *L, char *out, size_t len)
{
    const long bad = L->zero + L->ff + L->hdr + L->crc;
    return snprintf(out, len, "xfers %ld: ok %ld, invalid %ld (%.1f %%: all-00 %ld, all-FF %ld, bad header %ld, bad CRC %ld); "
                    "blocks %ld (%ld frames, longest %.3f s), short glitches %ld, skipped %ld, errors %ld, tx refused %ld",
                    L->xfers, L->ok, bad, L->xfers ? 100.0 * bad / L->xfers : 0.0, L->zero, L->ff, L->hdr, L->crc, L->blocks,
                    L->block_frames, L->block_ns_max / 1e9, L->glitches, L->skipped, L->errors, L->refused);
}

/* ---------------- tick timing ---------------- */
void ps_timing_add(ps_timing_t *t, long long ns)
{
    long b;
    if (ns < 0) ns = 0;
    b = ns < 0x7fffffffLL ? (long)((uint32_t)ns / 100000u) : (long)(ns / 100000);   /* [netopt] no 64-bit division (3 a tick) */
    if (!t->n || ns < t->min_ns) t->min_ns = ns;
    t->n++;
    t->sum_ns += ns;
    if (ns > t->max_ns) t->max_ns = ns;
    if (b >= PS_TIME_BUCKETS) t->over++; else t->hist[b]++;
}
long long ps_timing_pct(const ps_timing_t *t, int pct)
{
    long need, acc = 0;
    int b;
    if (!t->n) return 0;
    need = (long)((t->n * (long long)pct + 99) / 100);
    for (b = 0; b < PS_TIME_BUCKETS; b++) { acc += t->hist[b]; if (acc >= need) return (long long)(b + 1) * 100000; }
    return t->max_ns;
}
