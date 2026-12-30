/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* HOME page: which skin parts show, and in which state, for the current model. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#define PM_BASE 0                                           /* [optui] partmemo.h: the numbers of this file's questions */
#include "partmemo.h"
#include "sp16.h"
#include "home.h"

static int g_home_page = 0;                              /* [uipolish] home_walk is drawing HOME itself */
int HEAD_SIZE = 11, VALUE_SIZE = 21, VALUE_BASE = 45, VALUE_XSCALE = 80;
int MUTED_OPACITY = 30;                                    /* [pads] muted tile header, tuned against mute_track1_screen.png */
int NAME_SIZE = 23, NAME_XSCALE = 80, NAME_BASE = 20, NAME_INSET = 5;         /* tile sample names, tuned against the stock screen */       /* tuned against the stock screen */
static const uint32_t skin_text_041 = 0xffb5bec6;          /* LS_TextList text_041 (parameter value) */

static const char *digit_pic(const char *family, int d)
{
    static char buf[8][24];
    static int k;
    char *b = buf[k++ & 7];
    if (!strcmp(family, "gennum")) snprintf(b, 24, "p%04d_gennum%d", 151 + d, d);
    else snprintf(b, 24, "p%04d_masternum%d", 251 + d, d);
    return b;
}

static int ends(const char *s, const char *t)
{
    size_t a = strlen(s), b = strlen(t);
    return a >= b && !strcmp(s + a - b, t);
}

/* track number from a path like "L_200/ref_7_L_201/..." (1..16), or 0 */
static int track_of(const char *path)
{
    const char *r = strstr(path, "/ref_");
    if (!r || !strstr(r, "_L_201")) return 0;
    return atoi(r + 5);
}

static void decide(void *vctx, const char *path, const part_t *p, choice_t *ch)
{
    home_model_t *m = vctx;
    const char *k = p->key;
    const int t = PM_NUM(0, track_of(path));

    /* ---- top status bar (L_100) ---- */
    if (PM_HAS(path, "/ref_1_L_100/")) {
        if (PM_HAS(k, "_title") && !PM_HAS(k, "titlebase")) {
            if (PM_HAS(k, "titlehome")) ch->state = g_home_page ? "on" : "off";   /* [uipolish] bright only on HOME itself:
                                                     * below HOME it is a crumb, dimmed like every crumb but the last (stock) */
            else ch->show = 0;
        } else if (PM_HAS(k, "_p0111_midi")) { if (m->sync_icon == 1) ch->state = "on"; else ch->show = 0; }
        else if (PM_HAS(k, "_p0110_link")) { if (m->sync_icon == 2) ch->state = "on"; else ch->show = 0; }
        else if (PM_HAS(k, "syncicon")) ch->show = 0;
        else if (PM_HAS(k, "recicon")) ch->state = m->recording ? "on" : "off";
        else if (PM_HAS(k, "playicon")) ch->state = m->playing ? "on" : "off";
        else if (PM_HAS(k, "ccin")) ch->state = m->midi_in ? "on" : "off";      /* [midiicons] */
        else if (PM_HAS(k, "ccout")) ch->state = m->midi_out ? "on" : "off";
        return;
    }
    /* ---- BPM / quantize / scene / pattern / position header (L_110_1) ---- */
    if (PM_HAS(path, "/ref_1_L_110_1/")) {
        if (p->kind == P_F && PM_HAS(k, "_p0152_gennum0")) {
            int digits[15], i = p->index - 1, bpm10 = (int)(m->bpm * 10 + 0.5);
            digits[0] = bpm10 / 1000 % 10; digits[1] = bpm10 / 100 % 10; digits[2] = bpm10 / 10 % 10; digits[3] = bpm10 % 10;
            digits[4] = m->scene / 10 % 10; digits[5] = m->scene % 10;
            digits[6] = m->pattern / 10 % 10; digits[7] = m->pattern % 10;
            digits[8] = m->bar / 100 % 10; digits[9] = m->bar / 10 % 10; digits[10] = m->bar % 10;
            digits[11] = m->beat / 10 % 10; digits[12] = m->beat % 10;
            digits[13] = m->step / 10 % 10; digits[14] = m->step % 10;
            if (i < 4) { ch->show = 0; return; }              /* BPM: drawn with two decimals by walk_bpm() */
            if (i >= 0 && i < 15) ch->pic = digit_pic("gennum", digits[i]);
            return;
        }
        if (PM_HAS(k, "p0161_gendot")) { ch->show = 0; return; }   /* the BPM point: walk_bpm() */
        if (PM_HAS(k, "p0181_bpm")) { if (m->link_sync) ch->show = 0; return; }
        if (PM_HAS(k, "p0191_sync")) { if (!m->link_sync || m->sync_blink) ch->show = 0; return; }
        if (PM_HAS(k, "masternum") || PM_HAS(k, "masterdot") || PM_HAS(k, "p0190_master")
            || PM_HAS(k, "timetitle2")) { ch->show = 0; return; }
        if (PM_HAS(k, "quantizeoff")) { ch->pic = m->quantize_pic ? m->quantize_pic : "p0166_quantize16"; return; }   /* [sequencer] */
        if (PM_HAS(k, "p0195_scene") || PM_HAS(k, "p0196_pattern")) { ch->state = "off"; return; }
        if (PM_HAS(k, "tracksettingicon") || PM_HAS(k, "mixericon") || PM_HAS(k, "songicon") || PM_HAS(k, "utilityicon")) {
            ch->state = "off"; return;
        }
        if (p->kind == P_DS && p->color == 7) { ch->show = 0; return; }
        return;
    }
    /* ---- 16 track tiles (L_201_n) ---- */
    if (t) {
        const track_view_t *tv = &m->track[t - 1];
        if (p->kind == P_REF) return;
        if (tv->muted && p->kind != P_TEXT && !PM_HAS(k, "padbtn")) ch->opacity = MUTED_OPACITY;   /* [pads] header strip dimmed */
        if (PM_HAS(k, "_p1011_padno1")) { static char b[24]; snprintf(b, sizeof b, "p%04d_padno%d", 1010 + t, t); ch->pic = b;
                                          ch->tint = 0; return; }
        if (p->kind == P_TEXT) {                               /* sample name: left, clipped to the box */
            if (tv->type == 1) { ch->show = 0; return; }       /* [miditracks] THRU: walk_thru_tile */
            ch->text = tv->name; ch->text_size = NAME_SIZE; ch->text_xscale = NAME_XSCALE; ch->text_base = NAME_BASE;
            ch->text_inset = NAME_INSET; ch->text_align = 0; ch->text_color = (m->selected == t - 1) ? 0xffffffffu : 0xffcfd3de;   /* text_001 2slc / 1nrm */
            if (tv->name_dim) ch->text_color = (m->selected == t - 1) ? TEXT_DIM_GREY_SEL : TEXT_DIM_GREY;   /* [assetsmerge] marked dim   /* [plugintype] UI_STYLE dim */
            if (tv->motion) ch->text_trim = HOME_TILE_NAME_TRIM;   /* [mixermotion] the M badge's room: a long name ends earlier */
            return;
        }
        if (tv->plugin && (PM_HAS(k, "_p1031_smpl") || PM_HAS(k, "p1038_tsoff") || PM_HAS(k, "p1034_trigger")
                           || PM_HAS(k, "padindicatorc") || PM_HAS(k, "padindicatorr"))) { ch->show = 0; return; }   /* [uipolish] A4 */
        if (PM_HAS(k, "_p1031_smpl")) { ch->pic = tv->type == 1 ? "p1032_thru" : tv->type == 2 ? "p1033_midi" : "p1031_smpl"; return; }
        if (tv->type && (PM_HAS(k, "p1038_tsoff") || PM_HAS(k, "p1034_trigger") || PM_HAS(k, "padindicatorc")
                         || PM_HAS(k, "padindicatorr"))) { ch->show = 0; return; }   /* [miditracks] THRU / MIDI: type badge only */
        if (PM_HAS(k, "_p1038_tsoff")) {
            if (tv->ts >= 3) { ch->show = 0; return; }        /* [grain] GRN / [wave] WAV: drawn by home_walk_ts after the walk */
            ch->pic = tv->ts == 1 ? "p1039_tsrsmpl" : tv->ts == 2 ? "p1040_tsmtmp" : "p1038_tsoff"; return;
        }
        if (PM_HAS(k, "_p1034_trigger")) {
            ch->pic = tv->gate ? (tv->loop ? "p1037_gateloop" : "p1035_gate") : (tv->loop ? "p1036_triggerloop" : "p1034_trigger");
            return;
        }
        if (PM_HAS(k, "padindicator") && !PM_HAS(k, "padindicatorc")) { ch->tint = tv->color; return; }
        if (PM_HAS(k, "padindicatorc")) { ch->tint = tv->ts ? tv->color : 0xff5a616b; return; }  /* TS badge: grey when OFF */
        if (PM_HAS(k, "padbtn")) { ch->state = (m->selected == t - 1) ? "3fcs" : "1nrm"; return; }
        return;
    }
    /* ---- parameter dock (L_120 / L_121) ---- */
    if (PM_HAS(path, "/ref_1_L_120/")) {
        if (p->kind == P_DS && p->color == 4) { ch->show = 0; return; }
        if (PM_HAS(k, "parametername")) {                      /* the knob's name picture */
            const int n = PM_NUM(2, ref_num(path, 2));          /* inner ref_N_L_121 */
            if (n >= 1 && n <= 6 && m->knob[n - 1].label) {
                ch->pic = m->knob[n - 1].label;
                if (m->knob[n - 1].dim) ch->opacity = 35;      /* stock greys an inactive parameter's name */
                return;
            }
            ch->show = 0; return;
        }
        if (PM_HAS(k, "_p0502_headt1")) { static char b[24]; snprintf(b, sizeof b, "p%04d_headt%d", 502 + m->selected, m->selected + 1);
                                          ch->pic = b; return; }
        if (PM_HAS(k, "parameterbase_2") || PM_HAS(k, "recordframe")) ch->show = 0;
        return;
    }
    (void)ends;
}

#define DOCK_Y 405                                          /* L_120 at y 391, its cells at +14 */
static const int CELL_X[6] = {11, 150, 288, 426, 564, 702};

static void fill(emit_fn emit, void *ectx, int x, int y, int w, int h, uint32_t argb)
{
    draw_op_t o;
    if (w <= 0 || h <= 0) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = argb;
    emit(ectx, &o);
}

static void walk_dock(const home_model_t *m, emit_fn emit, void *ectx)
{
    int i;
    for (i = 0; i < 6; i++) {
        const knob_view_t *k = &m->knob[i];
        int x = CELL_X[i];
        if (k->value[0]) {
            draw_op_t o;
            memset(&o, 0, sizeof o);
            o.kind = OP_TEXT; o.text = k->value; o.x = x; o.y = DOCK_Y + VALUE_BASE; o.w = 87; o.h = 24;
            o.align = 1; o.size = VALUE_SIZE; o.xscale = VALUE_XSCALE; o.argb = k->dim ? 0xff3b4140 : k->vcolor ? k->vcolor : skin_text_041;   /* [motionrec] */
            emit(ectx, &o);
        }
        if (k->gauge) {
            int gx = x + 9, gw = 71, gy = DOCK_Y + 49;
            fill(emit, ectx, gx, gy, gw, 3, skin_color(12));
            const uint32_t gc = k->dim ? 0xff3b4140u : k->vcolor ? k->vcolor : skin_color(13);   /* [integrate] greyed (stock MIDI track HOME) [motionrec] */
            if (k->gauge == 1) fill(emit, ectx, gx, gy, (int)(gw * k->pos + 0.5f), 3, gc);
            else {
                int mid = gx + gw / 2, to = gx + (int)(gw * k->pos + 0.5f);
                fill(emit, ectx, to < mid ? to : mid, gy, to < mid ? mid - to : to - mid, 3, gc);
                fill(emit, ectx, mid, gy, 1, 3, skin_color(11));
            }
            fill(emit, ectx, x + 8, gy, 1, 3, skin_color(11));
            fill(emit, ectx, x + 80, gy, 1, 3, skin_color(11));
        }
    }
}

/* ---- master level meter (baked in from the GPU layer, notes/gpu/unit-2026-11-22/gfxd.c, 2026-11-22/23) ----
 * Scale = stock's LevelMeterParts mapping (milli-dB -> 0..238 px): +3 dB = top, 0 dB = 218 px (20 px for 0..+3),
 * 4 px per dB down to -50 dB = 18 px, then the last 18 px down to -54 dB.
 * Look = our colour ramp (style 2): green -> yellow between 120 and 218 px, red above 0 dB (218 px).
 * Movement = fast rise (eased at 45/s), even fall at 260 px/s; peak marker (2 px) falls at 60 px/s. */
float meter_px(float l)
{
    float p;
    if (l > 3000) return 238.0f;
    if (l > 0) p = 238.0f - (3000 - l) / 150.0f;
    else if (l > -50000) p = 218.0f - (-l) / 250.0f;
    else if (l > -54000) p = 18.0f - (-50000 - l) / 222.2222f;
    else p = 0.0f;
    return p < 0.0f ? 0.0f : p;
}

void meter_step(float *bar, float *peak, float target, float dt)
{
    float k = dt * 45.0f > 1.0f ? 1.0f : dt * 45.0f;
    if (target > *bar) *bar += (target - *bar) * k;                       /* fast attack */
    else { *bar -= 260.0f * dt; if (*bar < target) *bar = target; }       /* even fall */
    if (*bar > *peak) *peak = *bar;
    else { *peak -= 60.0f * dt; if (*peak < *bar) *peak = *bar; }
    if (*peak < 0.5f) *peak = 0.0f;
}

/* [metertheme] the level meters show who leads and where the audio goes (user 2026-12-16): 0 = the normal green ->
 * yellow ramp, 1 = Ableton Link (following Live): deep -> light blue, 2 = EMBERLINE sending: dark ember -> the
 * EMBERLINE orange (the Bridge's gradient). Both on: the bar is EMBERLINE, the peak marker Ableton blue. Red above
 * 0 dB stays in every theme (clipping must still warn). */
int g_meter_body, g_meter_peak;
void meter_theme_set(int body, int peak) { g_meter_body = body; g_meter_peak = peak; }
int meter_theme_key(void) { return g_meter_body * 3 + g_meter_peak; }
uint32_t meter_theme_col(int theme, float t)                 /* t = 0 (bottom) .. 1 (0 dB) */
{
    static const uint32_t ramp[3][3] = {
        {0, 0, 0},
        {0x1a3fa8u, 0x2f7bffu, 0x8fd0ffu},                   /* Ableton Link blue */
        {0x5a2a16u, 0xe8622cu, 0xffb27au},                   /* EMBERLINE ember */
    };
    uint32_t a, b;
    float f;
    int c, out = 0;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    if (theme < 1 || theme > 2) theme = 2;
    if (t < 0.6f) { a = ramp[theme][0]; b = ramp[theme][1]; f = t / 0.6f; }
    else { a = ramp[theme][1]; b = ramp[theme][2]; f = (t - 0.6f) / 0.4f; }
    for (c = 0; c < 3; c++) {
        const int sa = (int)(a >> (16 - 8 * c) & 255), sb = (int)(b >> (16 - 8 * c) & 255);
        out |= (int)(sa + (sb - sa) * f + 0.5f) << (16 - 8 * c);
    }
    return 0xff000000u | (uint32_t)out;
}

static uint32_t meter_col_theme(float h, int theme)
{
    if (theme && h <= 218.0f) return meter_theme_col(theme, h / 218.0f);
    {
    float r, g, b, t;
    if (h > 218.0f) { r = 1.0f; g = 0.15f; b = 0.1f; }
    else {
        t = (h - 120.0f) / 98.0f; t = t < 0 ? 0 : t > 1 ? 1 : t; t = t * t * (3.0f - 2.0f * t);    /* smoothstep */
        r = 0.1f + 0.9f * t; g = 0.95f - 0.10f * t; b = 0.35f - 0.25f * t;
    }
    return 0xff000000u | (uint32_t)(r * 255.0f + 0.5f) << 16 | (uint32_t)(g * 255.0f + 0.5f) << 8 | (uint32_t)(b * 255.0f + 0.5f);
    }
}
const image_t *ramp_picture(int kind, int theme, uint32_t (*col)(int row, int h, int theme), int w, int h)
{
    static struct { image_t im; unsigned gen; } R[4][3];
    image_t *im;
    int r, c;
    if (theme < 0 || theme > 2) theme = 0;
    im = &R[kind & 3][theme].im;
    if (!im->px || R[kind & 3][theme].gen != skin_generation()) {   /* another set (DAY): its colours */
        const int had = im->px != NULL;
        if (!had && !(im->px = malloc(sizeof(uint32_t) * (size_t)w * (size_t)h))) return NULL;
        im->w = w; im->h = h;
        for (r = 0; r < h; r++) for (c = 0; c < w; c++) im->px[(h - 1 - r) * w + c] = col(r, h, theme) | 0xff000000u;
        R[kind & 3][theme].gen = skin_generation();
        if (had) skin_image_dirty(im);
    }
    return im;
}
void ramp_bar(int kind, int theme, uint32_t (*col)(int row, int h, int theme), int x, int bottom, int w, int n, int h, emit_fn emit, void *ectx)
{
    draw_op_t o;
    if (n > h) n = h;
    if (n <= 0) return;
    memset(&o, 0, sizeof o);
    if (!(o.im = ramp_picture(kind, theme, col, w, h))) return;
    o.kind = OP_IMAGE; o.x = x; o.y = bottom - n; o.w = w; o.h = n; o.sy = h - n; o.opacity = 100;
    emit(ectx, &o);
}
static uint32_t meter_row(int row, int h, int theme)          /* in THEME DAY the renderer maps a fill's colour: so does the picture */
{
    (void)h;
    return skin_op_color(meter_col_theme((float)row, theme), 0);
}

const image_t *home_meter_picture(int theme) { return ramp_picture(0, theme, meter_row, METER_W, METER_H); }

static void walk_meter(const home_model_t *m, emit_fn emit, void *ectx)
{
    int c;
    for (c = 0; c < 2; c++) {
        int x = c ? METER_X1 : METER_X0, h = (int)(m->meter[c] + 0.5f), ph = (int)(m->peak[c] + 0.5f);
        if (h > METER_H) h = METER_H;
        ramp_bar(0, g_meter_body, meter_row, x, METER_BOTTOM, METER_W, h, METER_H, emit, ectx);
        if (ph >= 2) fill(emit, ectx, x, METER_BOTTOM - ph, METER_W, 2, meter_col_theme((float)ph, g_meter_peak));   /* peak marker */
    }
}

/* BPM with two decimals in the BPM box (stock shows one): gennum digits 11 px wide + the 5 px point, laid out to fit
 * the 64 px box at x 100..164 (L_110_1 at 18,36): 102 113 124 . 135 140 151; no leading zero below 100. */
static void walk_bpm(const home_model_t *m, emit_fn emit, void *ectx)
{
    static const int X[5] = {102, 113, 124, 140, 151};
    int v = (int)(m->bpm * 100.0 + 0.5), d[5], i;
    image_t *dot = skin_picture("p0161_gendot");
    draw_op_t o;
    d[0] = v / 10000 % 10; d[1] = v / 1000 % 10; d[2] = v / 100 % 10; d[3] = v / 10 % 10; d[4] = v % 10;
    for (i = 0; i < 5; i++) {
        image_t *im;
        if (i == 0 && d[0] == 0) continue;
        im = skin_picture(digit_pic("gennum", d[i]));
        if (!im) continue;
        memset(&o, 0, sizeof o);
        o.kind = OP_IMAGE; o.im = im; o.x = X[i]; o.y = 63; o.w = im->w; o.h = im->h; o.opacity = m->bpm_dim ? (m->bpm_dim > 1 ? m->bpm_dim : 40) : 100;   /* [sampling2] bpm_dim > 1 = that opacity */
        emit(ectx, &o);
    }
    if (dot) {
        memset(&o, 0, sizeof o);
        o.kind = OP_IMAGE; o.im = dot; o.x = 135; o.y = 73; o.w = dot->w; o.h = dot->h; o.opacity = m->bpm_dim ? (m->bpm_dim > 1 ? m->bpm_dim : 40) : 100;   /* [sampling2] bpm_dim > 1 = that opacity */
        emit(ectx, &o);
    }
}

/* Ableton Link has no stock status picture: our text in the same place and colour as stock's LINK / MIDI pictures */
static void walk_sync_text(const home_model_t *m, emit_fn emit, void *ectx)
{
    draw_op_t o;
    if (m->sync_icon != 3) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = "A.LINK"; o.x = 740; o.y = 22; o.w = 42; o.h = 14; o.clip_y = 8;
    o.align = 2; o.size = 15; o.xscale = 85; o.argb = 0xffcecbce;
    emit(ectx, &o);
}

/* [grain] the "GRN" TIME STRETCH badge of a GRAIN track (our 1.63 picture p07d7_tsgrain, drawn in code: decker, 9 px
 * caps from y + 3, centred in the 42x15 box, stock's tile-icon ink 0b0f0b; the box behind is the stock badge base in
 * the track's colour, as for RSMPL / M.TMP). x, y = the badge's top left (HOME tile + 75, + 10). */
void home_walk_ts(int ts, int x, int y, emit_fn emit, void *ectx);
void home_walk_grn(int x, int y, emit_fn emit, void *ectx) { home_walk_ts(3, x, y, emit, ectx); }

/* [wave] the code-drawn TIME STRETCH badges of our engines: ts 3 = "GRN" (GRAIN), ts 4 = "WAV" (WAVE, the same style) */
void home_walk_ts(int ts, int x, int y, emit_fn emit, void *ectx)
{
    draw_op_t o;
    if (ts < 3) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = ts == 4 ? "WAV" : "GRN"; o.x = x; o.y = y + 12; o.w = 42; o.h = 15; o.clip_y = y;
    o.align = 1; o.size = 12; o.xscale = 100; o.argb = 0xff0b0f0bu;
    emit(ectx, &o);
}

/* [miditracks] a THRU tile: "SOURCE :" (p1041_source) + LINE IN, as stock (emulator 2026-11-26, s_m_home_midi.png) */
static void walk_thru_tile(int x0, int y0, uint32_t argb, emit_fn emit, void *ectx)
{
    draw_op_t o;
    image_t *im = skin_picture("p1041_source");
    memset(&o, 0, sizeof o);
    if (im) { o.kind = OP_IMAGE; o.im = im; o.x = x0 + 8; o.y = y0 + 43; o.w = im->w; o.h = im->h; o.opacity = 100; emit(ectx, &o); }
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = "LINE IN"; o.x = x0 + 73; o.y = y0 + 53; o.w = 90; o.h = 24; o.size = 20; o.xscale = 90;
    o.argb = argb; emit(ectx, &o);
}

static void walk_grn_tiles(const home_model_t *m, emit_fn emit, void *ectx)
{
    int i;
    for (i = 0; i < 16; i++)
        if (m->track[i].type == 1)
            walk_thru_tile(18 + (i % 4) * 176, 318 - (i / 4) * 70, m->selected == i ? 0xffffffffu : 0xffcfd3deu, emit, ectx);
    for (i = 0; i < 16; i++) {                               /* [plugintype] braces: the GRN / WAV line below ran once, with i = 16 */
        if (m->track[i].plugin) {                             /* [uipolish] A4: "PLUGIN" type badge in the badge box (tile +31,+10
                                                              * 42x15, track colour, the badge pictures' dark text) */
            const int bx = 18 + (i % 4) * 176 + 31, by = 318 - (i / 4) * 70 + 10;
            draw_op_t o;
            fill(emit, ectx, bx, by, 42, 15, m->track[i].color | 0xff000000u);
            memset(&o, 0, sizeof o);
            o.kind = OP_TEXT; o.text = m->track[i].plugin == 2 ? "INST" : "PLUGIN"; o.x = bx; o.y = by + 13;   /* [instruments] 2 = INSTRUMENT */ o.w = 42; o.h = 15; o.clip_y = by; o.size = 13; o.xscale = 74;
            o.align = 1; o.argb = 0xff101010u;
            emit(ectx, &o);
        }
        if (m->track[i].type == 0 && !m->track[i].plugin && m->track[i].ts >= 3) home_walk_ts(m->track[i].ts, 18 + (i % 4) * 176 + 75, 318 - (i / 4) * 70 + 10, emit, ectx);
    }
    for (i = 0; i < 16; i++)                                /* [motionrec] motion lanes: a cyan "M" badge bottom right */
        if (m->track[i].motion)                             /* [mixermotion] badge, left of the selected tile's corner */
            home_motion_badge(18 + (i % 4) * 176 + HOME_TILE_BADGE_X, 318 - (i / 4) * 70 + HOME_TILE_BADGE_Y, HOME_TILE_BADGE_W, HOME_TILE_BADGE_H, 11, 1, emit, ectx);
}

void home_motion_badge(int x, int y, int w, int h, int size, int st, emit_fn emit, void *ectx)
{
    draw_op_t o;
    if (st <= 0) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h;
    o.argb = st == 3 ? 0xff5a6468u : st == 4 ? 0xff1d6a7au : 0xff38c8e8u;
    emit(ectx, &o);
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = "M"; o.x = x; o.w = w; o.h = h; o.clip_y = y; o.y = y + h - (h - (size * 7 + 5) / 10) / 2;
    o.align = 1; o.size = size; o.xscale = w < 10 ? 70 : 100; o.argb = st == 4 ? 0xffb8e6ee : 0xff081418u;
    emit(ectx, &o);
}

void home_walk_meter(home_model_t *m, emit_fn emit, void *ectx) { walk_meter(m, emit, ectx); }   /* [trackmenu] TRACK SETTING / MIXER */

void home_decide(void *ctx, const char *path, const part_t *p, choice_t *ch) { decide(ctx, path, p, ch); }

void home_walk_header(home_model_t *m, emit_fn emit, void *ectx)
{
    walk_bpm(m, emit, ectx);
    walk_sync_text(m, emit, ectx);
}

/* The whole HOME page as draw operations (black background first). */
void home_walk(home_model_t *m, emit_fn emit, void *ectx)
{
    fill(emit, ectx, 0, 0, SCREEN_W, SCREEN_H, 0xff000000u);
    g_home_page = 1;                                        /* [uipolish] the status bar's HOME crumb lit */
    skin_walk("200", 0, 0, decide, m, emit, ectx);
    g_home_page = 0;
    walk_grn_tiles(m, emit, ectx);                          /* [grain] */
    home_walk_header(m, emit, ectx);
    walk_meter(m, emit, ectx);
    walk_dock(m, emit, ectx);
}

void home_model_default(home_model_t *m)
{
    static const uint32_t colors[16] = {   /* stock default track colours, read off the reference screen */
        0xffe8302e, 0xffeb5a28, 0xfff07c24, 0xfff2a521, 0xffeec525, 0xffd7e83a, 0xffa2e33a, 0xff4ee04c,
        0xff2fd89a, 0xff2cd3d6, 0xff2a8fe8, 0xff5a62e6, 0xff8a54e8, 0xffc43ae6, 0xffe83aa8, 0xffe83a6a};
    int i;
    memset(m, 0, sizeof *m);
    m->bpm = 120.0f; m->scene = 1; m->pattern = 1; m->bar = 1; m->beat = 1; m->step = 1;
    for (i = 0; i < 16; i++) m->track[i].color = skin_color(51 + i);
    {   /* HOME dock for a sample track: VOLUME, PAN, PITCH, TIME STRETCH, LOOP, TRIGGER MODE */
        static const char *labels[6] = {"p0807_parametername", "p0808_parametername", "p0653_parametername",
                                        "p0656_parametername", "p0655_parametername", "p0654_parametername"};
        static const char *values[6] = {"0", "C", "0.0", "OFF", "OFF", "OneShot"};
        static const int gauges[6] = {1, 2, 2, 0, 0, 0};
        static const float pos[6] = {0.0f, 0.5f, 0.5f, 0, 0, 0};
        for (i = 0; i < 6; i++) {
            m->knob[i].label = labels[i];
            snprintf(m->knob[i].value, sizeof m->knob[i].value, "%s", values[i]);
            m->knob[i].gauge = gauges[i]; m->knob[i].pos = pos[i];
        }
    }
    (void)colors;
}

/* [uipolish] see home.h: text dock labels that match the stock label pictures */
int DOCK_LABEL_SIZE = 13, DOCK_LABEL_XSCALE = 90, DOCK_LABEL_XSCALE_MIDI = 110, DOCK_LABEL_BASE = 424;   /* measured: caps ink 415..423 = the p07xx label pictures, glyph width ~ the pictures (RETRIGGER CNT) */
void dock_text_label(emit_fn emit, void *ectx, const char *text, int col, int lockable, int dim)
{
    dock_text_label_x(emit, ectx, text, col, lockable, dim, DOCK_LABEL_XSCALE);
}
void dock_text_label_x(emit_fn emit, void *ectx, const char *text, int col, int lockable, int dim, int xscale)
{
    static const int CX[6] = {11, 150, 288, 426, 564, 702};    /* the dock value columns (trackmenu_walk_dock) */
    draw_op_t o;
    uint32_t c = lockable ? 0xffb53839u : 0xff5a6973u;   /* stock dock-label grey 90,105,115 (song_setscale.png) */
    if (!text || !text[0] || col < 0 || col > 5) return;
    if (dim) c = 0xff000000u | ((c >> 16 & 255) * 35 / 100) << 16 | ((c >> 8 & 255) * 35 / 100) << 8 | (c & 255) * 35 / 100;
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = text; o.x = CX[col] - 6; o.y = DOCK_LABEL_BASE; o.w = 99; o.h = 13; o.clip_y = 405;
    o.align = 1; o.size = DOCK_LABEL_SIZE; o.xscale = xscale; o.argb = c; o.ellipsis = 1;
    emit(ectx, &o);
}

/* [uipolish] see home.h. The base picture p0121_titlebase (800x26) is cropped once per (x, w) into a cached picture. */
void statusbar_restore(int x, int w, emit_fn emit, void *ectx)
{
    static struct { int x, w; const image_t *src; image_t im; } cache[8];   /* [assetsday] src: a live set change re-crops */
    static int n = 0;
    const image_t *base = skin_picture("p0121_titlebase");
    image_t *im = NULL;
    draw_op_t o;
    int i, r, k = -1;
    if (!base || w <= 0 || x < 0 || x + w > base->w) return;
    for (i = 0; i < n; i++) if (cache[i].x == x && cache[i].w == w) { k = i; if (cache[i].src == base) im = &cache[i].im; }
    if (!im) {
        uint32_t *px = malloc(sizeof *px * (size_t)w * (size_t)base->h);
        if (!px) return;
        for (r = 0; r < base->h; r++) memcpy(px + (size_t)r * w, base->px + (size_t)r * base->w + x, sizeof *px * (size_t)w);
        i = k >= 0 ? k : n < 8 ? n++ : 7;
        free(cache[i].im.px);
        cache[i].x = x; cache[i].w = w; cache[i].src = base; cache[i].im.w = w; cache[i].im.h = base->h; cache[i].im.px = px;
        im = &cache[i].im;
        if (k >= 0) skin_image_dirty(im);
    }
    memset(&o, 0, sizeof o);
    o.kind = OP_IMAGE; o.im = im; o.x = x; o.y = 0; o.w = im->w; o.h = im->h; o.opacity = 100;
    emit(ectx, &o);
}
void crumb_home_dim(emit_fn emit, void *ectx)
{
    const image_t *h = skin_picture("p0082_titlehome_off");
    draw_op_t o;
    statusbar_restore(13, 52, emit, ectx);                 /* LS_L_100 o_1_p0082_titlehome 13,10 52x12 */
    if (!h) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_IMAGE; o.im = h; o.x = 19; o.y = 10; o.w = h->w; o.h = h->h; o.opacity = 100;   /* p0082_titlehome 19,10 */
    emit(ectx, &o);
}

int CRUMB_TEXT_SIZE = 14, CRUMB_TEXT_XSCALE = 108;   /* measured: caps ink rows 11..20, glyph width of the title pictures */
int crumb_tail(const char *prev_pic, int prev_x, const char *text, emit_fn emit, void *ectx)
{
    char b[64];
    const image_t *pv, *j = skin_picture("p0051_titlejoint");
    draw_op_t o;
    int x;
    snprintf(b, sizeof b, "%s_off", prev_pic);
    pv = skin_picture(b);
    if (!pv) return prev_x;
    statusbar_restore(prev_x, pv->w, emit, ectx);
    memset(&o, 0, sizeof o);
    o.kind = OP_IMAGE; o.im = pv; o.x = prev_x; o.y = 10; o.w = pv->w; o.h = pv->h; o.opacity = 100;
    emit(ectx, &o);
    x = prev_x + pv->w;
    if (j) {
        memset(&o, 0, sizeof o);
        o.kind = OP_IMAGE; o.im = j; o.x = x; o.y = 13; o.w = j->w; o.h = j->h; o.opacity = 100;
        emit(ectx, &o);
    }
    x += 9 + 5;                                            /* the joint, then the pictures' own 5-7 px left padding */
    statusbar_restore(x, 220, emit, ectx);
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = text; o.x = x; o.y = 21; o.w = 220; o.h = 14; o.clip_y = 6;
    o.align = 0; o.size = CRUMB_TEXT_SIZE; o.xscale = CRUMB_TEXT_XSCALE; o.argb = 0xffb9bec5u; o.ellipsis = 1;
    emit(ectx, &o);
    return x + 220;
}
PM_CHECK(64);                                              /* [optui] */
