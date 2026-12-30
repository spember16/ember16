/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* TRACK MENU > SEQUENCE and the BPM/QUANTIZE popup, drawn from the stock skin.
 * TM SEQUENCE: the shared TRACK MENU frame (trackmenu_walk_frame, SEQUENCE focused) + dock L_120 with header
 * p0527_headsequence and names OFFSET p0672,
 * RETRIGGER CNT p0673, RETRIGGER SPD p0674 (red = step-lockable), SHIFT p0675, SHIFT AREA p0676 (grey).
 * Reference: private/ref/stock_pages/tm_sequence.png.
 * BPM/QUANTIZE: layout L_250_2 (popup base p0352, title text_011, close p0396; TAP, BPM, SWING, AUDIO INPUT BPM,
 * NUDGE < RESET >, metronome, QUANTIZE OFF..1/8) over the HOME page dimmed by c002 (80 % black).
 * Reference: private/ref/stock_pages/bpm_quantize_popup.png. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#define PM_BASE 64                                           /* [optui] partmemo.h: the numbers of this file's questions */
#include "partmemo.h"
#include "sp16.h"
#include "home.h"
#include "tmseq.h"
#include "trackmenu.h"
#include "pbdetail.h"

int BPMQ_TITLE_SIZE = 20, BPMQ_TITLE_BASE = 19;
static const uint32_t TEXT_011 = 0xffffffff;

static void fill(emit_fn emit, void *ectx, int x, int y, int w, int h, uint32_t argb)
{
    draw_op_t o;
    if (w <= 0 || h <= 0) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = argb;
    emit(ectx, &o);
}

/* ================= TRACK MENU > SEQUENCE ================= */
/* [merge] the upper part is the shared TRACK MENU frame (src/trackmenu.c, SEQUENCE tile focused: best match to
 * tm_sequence.png of the three implementations, block 92.8 % vs 68.6 % for this file's former L_300 walk), the dock
 * is the shared trackmenu_walk_dock with the SEQUENCE header. */
void tmseq_walk(tmseq_model_t *m, emit_fn emit, void *ectx)
{
    if (m->tm) {
        m->tm->home = m->home;
        m->tm->focus = TM_SEQUENCE;
        trackmenu_walk_frame(m->tm, emit, ectx);
    } else fill(emit, ectx, 0, 0, SCREEN_W, SCREEN_H, 0xff000000u);
    trackmenu_walk_dock(m->knob, "p0527_headsequence", emit, ectx);
    if (m->step_held && m->tm) tmseq_walk_locks(m->tm->seq_lock, emit, ectx);
}

/* [tidy3] stock (check2_seq_steplock_held.png): no step tag; a held step's locked knob gets its label boxed in the red
 * record frame (as the MIDI dock, miditrack.c) */
void tmseq_walk_locks(int lock, emit_fn emit, void *ectx)
{
    static const int CX[3] = {11, 150, 288};
    int k;
    for (k = 0; k < 3; k++)
        if (lock >> k & 1) skin_sliced("p0631_recordframe", NULL, CX[k] + 3, 405 + 7, 81, 15, emit, ectx);
}

/* ================= [tidy3] SEQUENCE full page (LS_L_630) ================= */
static void pic_at(emit_fn emit, void *ectx, const char *name, int x, int y, uint32_t tint)
{
    draw_op_t o;
    image_t *im = skin_picture(name);
    if (!im) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_IMAGE; o.im = im; o.x = x; o.y = y; o.w = im->w; o.h = im->h; o.opacity = 100; o.tint = tint;
    emit(ectx, &o);
}

/*
 * -47..47 range + 6), as the TRACK MENU strip moves it. UNVERIFIED for OFFSET != 0 (stock adds 11 px from step 9 on in
 * that branch; not reproduced until a capture shows it). */
enum { SF_LEFT_X = 18, SF_LEFT_W = 68 };                     /* [euclid] MODE FULL HALF PARAM */
static void sf_text(emit_fn emit, void *ectx, const char *t, int x, int base, int w, int size, uint32_t argb)
{
    draw_op_t o;
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = t; o.x = x; o.y = base; o.w = w; o.h = size + 4; o.align = 1; o.size = size; o.xscale = 90; o.argb = argb;
    emit(ectx, &o);
}

int seqfull_mark_x(int idx, int offset)
{
    return 69 + 44 * idx + (offset ? (int)(offset * 0.92f) : 0);
}

static int sf_button(const char *k)
{
    if (!strncmp(k, "bt_2_p0002", 10) || !strncmp(k, "ot_2_p0022", 10) || !strncmp(k, "f_1_p5011", 9)) return 1;
    if (!strncmp(k, "bt_3_p0003", 10) || !strncmp(k, "ot_3_p0023", 10) || !strncmp(k, "f_1_p5012", 9)) return 2;
    if (!strncmp(k, "bt_2_p0004", 10) || !strncmp(k, "ot_2_p0024", 10) || !strncmp(k, "f_1_p5013", 9)) return 3;
    if (!strncmp(k, "bt_1_p0002", 10) || !strncmp(k, "ot_1_p0022", 10) || !strncmp(k, "f_1_p5014", 9)) return 4;
    if (!strncmp(k, "bt_1_p0003", 10) || !strncmp(k, "ot_2_p0023", 10) || !strncmp(k, "f_1_p5015", 9)) return 5;
    if (!strncmp(k, "bt_2_p0003", 10) || !strncmp(k, "ot_1_p0023", 10) || !strncmp(k, "f_1_p5016", 9)) return 6;
    if (!strncmp(k, "bt_1_p0004", 10) || !strncmp(k, "ot_1_p0024", 10) || !strncmp(k, "f_1_p5017", 9)) return 7;
    if (!strncmp(k, "bt_1_p0001", 10) || !strncmp(k, "f_1_p5018", 9)) return 8;
    if (!strncmp(k, "bt_2_p0001", 10) || !strncmp(k, "f_1_p5019", 9)) return 9;
    return 0;
}

static void sf_decide(void *vctx, const char *path, const part_t *p, choice_t *ch)
{
    seqfull_model_t *m = vctx;
    const char *k = p->key;
    int b;
    (void)path;
    if (p->kind == P_REF) { ch->show = 0; return; }             /* header + dock drawn by their walkers */
    if (PM_HAS(k, "seqarrow") || PM_HAS(k, "p5051_half") || PM_HAS(k, "p5052_param")) { ch->show = 0; return; }
    if (p->kind == P_DS && (p->color == 63 || p->color == 51)) { ch->show = 0; return; }   /* step lines: drawn below */
    if (PM_HAS(k, "padindicator")) {                            /* ft_n: step n of the bar, track colour / c067 */
        const int i = (p->index - 1) & 15;
        if (i == m->blink_hide) { ch->show = 0; return; }
        const uint32_t col = m->home->track[m->home->selected & 15].color | 0xff000000u;
        ch->tint = m->on[i] ? 0xff000000u | trackmenu_step_color(col, m->shade[i]) : skin_color(67) | 0xff000000u;
        if (m->out[i]) ch->tint = 0xff000000u | (ch->tint >> 2 & 0x3f3f3fu);   /* [polylong] outside the track's loop */
        return;
    }
    if (PM_HAS(k, "scalenum")) { ch->tint = 0xff5a6973u; return; }   /* c111 grey (capture 90,105,115) */
    b = sf_button(k);
    if (b >= 1 && b <= 3 && !m->no_mode) { ch->show = 0; return; }   /* [euclid] FULL / HALF / PARAM: drawn narrower below */
    if (b) {
        const int dis = b >= 4 && b <= 7 && b - 4 >= m->nbars;  /* */
        if (p->kind == P_OT) ch->state = (b <= 3 ? b - 1 == m->mode : b - 4 == m->bar) ? "on" : "off";
        else if (p->kind == P_BT) ch->state = m->pressed == b && !dis ? "2slc" : "1nrm";
        if (dis) ch->opacity = p->kind == P_F ? 30 : 20;       /* measured: body / lamp ~20 %, label ~30 % */
    }
}

static int sf_nomode;                                        /* [switches] the layout last drawn (hit tests) */
void seqfull_walk(seqfull_model_t *m, emit_fn emit, void *ectx)
{
    const uint32_t col = m->home->track[m->home->selected & 15].color | 0xff000000u;
    int i;
    fill(emit, ectx, 0, 100, SCREEN_W, 291, 0xff000000u);
    skin_walk("630", 0, 0, sf_decide, m, emit, ectx);
    sf_nomode = m->no_mode;
    if (!m->no_mode) {   /* [euclid] the left group with MODE first: four 68 px buttons in the space of stock's three 94 px ones, same
         * body (p0001_genbtn), lamp (p0021_indicator) and label pictures */
        static const char *lab[3] = {"p5011_full", "p5012_half", "p5013_param"};
        int j;
        for (j = 0; j < 4; j++) {
            const int x = SF_LEFT_X + j * (SF_LEFT_W + 4), id = j == 0 ? 11 : j;
            const int lit = j == 0 ? m->euclid : j - 1 == m->mode;
            skin_sliced("p0001_genbtn", m->pressed == id ? "2slc" : "1nrm", x, 318, SF_LEFT_W, 64, emit, ectx);
            skin_sliced("p0021_indicator", lit ? "on" : "off", x + 6, 323, SF_LEFT_W - 12, 4, emit, ectx);
            if (j == 0) {
                sf_text(emit, ectx, "MODE", x, 345, SF_LEFT_W, 12, 0xff8a98a3u);
                sf_text(emit, ectx, m->euclid == 2 ? "RHYTHM" : m->euclid ? "EUCLID" : "STANDARD", x, 364, SF_LEFT_W, 14, 0xffffffffu);
            } else {
                image_t *im = skin_picture(lab[j - 1]);
                if (im) pic_at(emit, ectx, lab[j - 1], x + (SF_LEFT_W - im->w) / 2, 351 - im->h / 2, 0);
            }
        }
    }
    for (i = 0; i < 16; i++) {
        const int px = 61 + 44 * i;
        uint32_t c = m->on[i] ? 0xff000000u | trackmenu_step_color(col, m->shade[i]) : skin_color(67) | 0xff000000u;
        if (!m->on[i]) continue;
        if (m->out[i]) c = 0xff000000u | (c >> 2 & 0x3f3f3fu);           /* [polylong] */
        if (m->shade[i] == 1) pic_at(emit, ectx, "p5051_half", px + 4, 172, 0);
        if (m->shade[i] == 2) pic_at(emit, ectx, "p5052_param", px + 5, 172, 0);
        {
            const int x = seqfull_mark_x(i, m->off[i]);
            if (x >= 20 && x <= 779) fill(emit, ectx, x, 219, 1, 50, c);       /* the ds c063 line, step colour */
            if (m->retrig[i]) { pic_at(emit, ectx, "p5044_seqarrow02black", x - 7, 199, 0); pic_at(emit, ectx, "p5043_seqarrow02", x - 6, 200, c); }
            else { pic_at(emit, ectx, "p5042_seqarrow01brack", x - 8, 199, 0); pic_at(emit, ectx, "p5041_seqarrow01", x - 7, 200, c); }
        }
    }
    if (m->readout && m->readout[0]) {                              /* [polylong] group / loop line */
        draw_op_t o;
        memset(&o, 0, sizeof o);
        o.kind = OP_TEXT; o.text = m->readout; o.x = 318; o.y = 296; o.w = 464; o.h = 16; o.clip_y = 290;
        o.align = 0; o.size = 13; o.xscale = 90; o.argb = 0xff8a98a3u;
        emit(ectx, &o);
    }
}

static const struct { int x, y, w, h, id; } SEQFULL_STOCK[3] = {   /* [switches] no MODE: stock's 94 px FULL HALF PARAM */
    {18, 318, 94, 64, 1}, {114, 318, 94, 64, 2}, {210, 318, 94, 64, 3}};
static const struct { int x, y, w, h, id; } SEQFULL_T[] = {
    {18, 318, 68, 64, 11}, {90, 318, 68, 64, 1}, {162, 318, 68, 64, 2}, {234, 318, 68, 64, 3},   /* [euclid] MODE first */
    {318, 318, 74, 64, 4}, {394, 318, 74, 64, 5}, {470, 318, 74, 64, 6}, {546, 318, 74, 64, 7},
    {634, 318, 71, 64, 8}, {711, 318, 71, 64, 9}, {18, 36, 71, 50, 10}};
enum { SEQFULL_N = sizeof SEQFULL_T / sizeof SEQFULL_T[0] };
/* [bigknob] the buttons in reading order (back icon, then the bottom row left to right) for the selector walk */
int seqfull_boxes(int box[][5], int max)
{
    int n = 0, i, k;
    for (k = 0; k < SEQFULL_N && n < max; k++) {
        i = k == 0 ? SEQFULL_N - 1 : k - 1;
        if (sf_nomode && SEQFULL_T[i].id == 11) continue;                  /* [switches] */
        box[n][0] = SEQFULL_T[i].x; box[n][1] = SEQFULL_T[i].y; box[n][2] = SEQFULL_T[i].w; box[n][3] = SEQFULL_T[i].h; box[n][4] = SEQFULL_T[i].id;
        if (sf_nomode && SEQFULL_T[i].id >= 1 && SEQFULL_T[i].id <= 3) {
            const int j = SEQFULL_T[i].id - 1;
            box[n][0] = SEQFULL_STOCK[j].x; box[n][2] = SEQFULL_STOCK[j].w;
        }
        n++;
    }
    return n;
}
int seqfull_hit(int x, int y)
{
#define T SEQFULL_T
    size_t i;
    if (sf_nomode) {                                                       /* [switches] stock's left group */
        for (i = 0; i < 3; i++) if (sp16_in(x, y, SEQFULL_STOCK[i].x, SEQFULL_STOCK[i].y, SEQFULL_STOCK[i].w, SEQFULL_STOCK[i].h)) return SEQFULL_STOCK[i].id;
        if (x < 304 && y >= 318 && y < 382) return 0;
    }
    for (i = 0; i < sizeof T / sizeof T[0]; i++)
        if (sp16_in(x, y, T[i].x, T[i].y, T[i].w, T[i].h)) return T[i].id;
    return 0;
#undef T
}

/* ================= BPM/QUANTIZE popup ================= */

static int bq_wide(const bpmq_model_t *m) { return !m->key_show ? 0 : m->ext == 2 ? 2 : 1; }   /* [bpmkey] 1, [djkey] 2 = PRO DJ LINK */
static int bq_wide_hit;                                       /* [bpmkey] the layout last drawn (bpmq_hit has no model) */

static const char *bpmnum(int d) { static char b[4][24]; static int i; char *s = b[i++ & 3]; snprintf(s, 24, "p%04d_bpmnum%d", 375 + d, d); return s; }
static const char *bpmnums(int d) { static char b[4][24]; static int i; char *s = b[i++ & 3]; snprintf(s, 24, "p%04d_bpmnums%d", 385 + d, d); return s; }

static void bq_decide(void *vctx, const char *path, const part_t *p, choice_t *ch)
{
    bpmq_model_t *m = vctx;
    const char *k = p->key;
    (void)path;
    /* [integrate] stock by sync source (stockcheck cap2_pop_*.png): PRO DJ LINK = the left column is MASTER PLAYER SELECT
     * 1-4 + AUTO (External_AUTO parts; shown dimmed: no player selection built) and the BPM label sits centred over the
     * BPM box (f_1_p0181 + ds_3 / ds_4); else TAP + AUDIO INPUT BPM with the BPM label at 270 (f_2, ds_13 / ds_14) */
    const int pdjl = m->ext == 2;
    if (bq_wide(m) == 2) {                                     /* [djkey] PLAYERS | BPM 313+120 | SWING 441+120 | KEY 569 */
        if (!strcmp(k, "f_1_p0181_bpm")) ch->dx = -36;
        else if (!strcmp(k, "ds_3_c004") || !strcmp(k, "ds_4_c004")) { ch->show = 0; return; }   /* rules: bq_key */
        else if (p->kind == P_F && PM_HAS(k, "_p0375_bpmnum0") && p->index <= 6) ch->dx = p->index <= 3 ? -16 : -83;
        else if (PM_HAS(k, "f_1_p0395_bpmdot") || PM_HAS(k, "f_1_p0385_bpmnums0")) ch->dx = -16;
        else if (PM_HAS(k, "p0369_swingpercent")) ch->dx = -83;
        else if (PM_HAS(k, "p0189_swing")) ch->dx = -106;
        else if (PM_HAS(k, "guidev") || PM_HAS(k, "guidebase")) { ch->show = 0; return; }   /* no room: the white frame shows focus */
        else if (PM_HAS(k, "selectcursor") || PM_HAS(k, "bt_1_p0356_framebase") || PM_HAS(k, "bt_2_p0356_framebase")) {
            ch->dx = p->index == 1 ? 0 : -70; ch->dw = -72;
        }
    } else if (bq_wide(m)) {                                   /* [bpmkey] TAP 98+88 | BPM 194+160 | SWING 362+140 | KEY 510 */
        if (!strcmp(k, "bt_5_p0001_genbtn")) ch->dw = -120;
        else if (!strcmp(k, "f_2_p0212_tap")) ch->dx = -60;
        else if (!strcmp(k, "f_2_p0181_bpm")) ch->dx = -76;
        else if (!strcmp(k, "ds_13_c004") || !strcmp(k, "ds_14_c004")) { ch->show = 0; return; }   /* rules: bpmq_walk */
        else if (p->kind == P_F && PM_HAS(k, "_p0375_bpmnum0") && p->index <= 6) ch->dx = p->index <= 3 ? -139 : -172;
        else if (PM_HAS(k, "f_1_p0395_bpmdot") || PM_HAS(k, "f_1_p0385_bpmnums0")) ch->dx = -139;
        else if (PM_HAS(k, "p0369_swingpercent")) ch->dx = -172;
        else if (PM_HAS(k, "p0189_swing")) ch->dx = -175;
        else if (PM_HAS(k, "guidev") || PM_HAS(k, "guidebase")) ch->dx = p->index == 1 ? -151 : -200;
        else if (PM_HAS(k, "selectcursor") || PM_HAS(k, "bt_1_p0356_framebase") || PM_HAS(k, "bt_2_p0356_framebase")) {
            ch->dx = p->index == 1 ? -119 : -149; ch->dw = p->index == 1 ? -32 : -52;
        }
    }
    if (PM_HAS(k, "mplayer") || PM_HAS(k, "p0213_auto") || PM_HAS(k, "p0026_indicatorumber") || PM_HAS(k, "indicatorumberl")
        || PM_HAS(k, "indicatorumberr") || PM_HAS(k, "4radiobtn") || PM_HAS(k, "p0211_") || !strcmp(k, "bt_2_p0001_genbtn")
        || !strcmp(k, "ds_9_c004") || !strcmp(k, "ds_10_c004")) {
        /*
         * picked master (AUTO: the followed one); AUTO enabled with any player, its indicator on in AUTO */
        const int any = m->pl_present[0] | m->pl_present[1] | m->pl_present[2] | m->pl_present[3];
        const int n = PM_HAS(k, "radiobtntl") || PM_HAS(k, "mplayer1") || !strcmp(k, "ot_1_p0027_indicatorumberl") ? 1
                    : PM_HAS(k, "radiobtntr") || PM_HAS(k, "mplayer2") || !strcmp(k, "ot_1_p0028_indicatorumberr") ? 2
                    : PM_HAS(k, "radiobtnbl") || PM_HAS(k, "mplayer3") || !strcmp(k, "ot_2_p0027_indicatorumberl") ? 3
                    : PM_HAS(k, "radiobtnbr") || PM_HAS(k, "mplayer4") || !strcmp(k, "ot_2_p0028_indicatorumberr") ? 4 : 0;
        if (!pdjl || PM_HAS(k, "ot_1_p0026")) { ch->show = 0; return; }
        if (PM_HAS(k, "indicatorumber")) { ch->state = (n ? m->pl_lit[n - 1] : m->auto_on) ? "on" : "off"; return; }
        if (p->kind == P_BT) ch->state = "1nrm";
        if (n ? !m->pl_present[n - 1] : !any) ch->opacity = 40;
        return;
    }
    if (!strcmp(k, "f_1_p0212_tap") || !strcmp(k, "bt_3_p0001_genbtn")
        || (PM_HAS(k, "ot_2_p0022") && p->y < 300) || (PM_HAS(k, "ot_3_p0022") && p->y < 300)
        || (PM_HAS(k, "ot_2_p0024") && p->y < 300) || (PM_HAS(k, "ot_3_p0024") && p->y < 300)) { ch->show = 0; return; }
    if (!strcmp(k, "f_1_p0181_bpm") || !strcmp(k, "ds_3_c004") || !strcmp(k, "ds_4_c004")) { if (!pdjl) ch->show = 0; return; }
    if (!strcmp(k, "f_2_p0181_bpm") || !strcmp(k, "ds_13_c004") || !strcmp(k, "ds_14_c004")) { if (pdjl) ch->show = 0; return; }
    if (pdjl && (PM_HAS(k, "f_2_p0212_tap") || !strcmp(k, "bt_5_p0001_genbtn") || PM_HAS(k, "p0322_audioinputbpm") || PM_HAS(k, "p0370_bpmnumbar")
                 || PM_HAS(k, "f_7_p0375") || PM_HAS(k, "f_8_p0375") || PM_HAS(k, "f_9_p0375") || PM_HAS(k, "f_2_p0395_bpmdot")
                 || PM_HAS(k, "f_2_p0385_bpmnums") || PM_HAS(k, "p0323_set") || !strcmp(k, "bt_4_p0001_genbtn") || !strcmp(k, "ft_3_p0356_framebase")
                 || !strcmp(k, "ds_11_c004") || !strcmp(k, "ds_12_c004"))) { ch->show = 0; return; }
    /* DIN / USB MIDI (and ours: Ableton Link): TAP, the BPM value, NUDGE and AUDIO INPUT BPM dimmed */
    if ((m->ext == 1 && (PM_HAS(k, "f_2_p0212_tap") || PM_HAS(k, "p0371_arrowl") || PM_HAS(k, "p0372_arrowr")))
        || (m->ext && ((p->kind == P_F && PM_HAS(k, "_p0375_bpmnum0") && p->index <= 3) || PM_HAS(k, "f_1_p0395_bpmdot") || PM_HAS(k, "f_1_p0385_bpmnums")))) {
        if (PM_HAS(k, "f_1_p0385_bpmnums0")) ch->pic = bpmnums((int)(m->bpm * 10 + 0.5) % 10);
        if (p->kind == P_F && PM_HAS(k, "_p0375_bpmnum0")) {
            int i = p->index - 1, bpm10 = (int)(m->bpm * 10 + 0.5);
            if (i == 0 && bpm10 < 1000) { ch->show = 0; return; }
            ch->pic = bpmnum(i == 0 ? bpm10 / 1000 % 10 : i == 1 ? bpm10 / 100 % 10 : bpm10 / 10 % 10);
        }
        ch->opacity = 40; return;
    }
    /*
     * value, else 3 digits (leading zero hidden) + dot + tenths at 110..204 y 267; SET (bt_4 211,261 75x50) enabled only
     * with a value while INTERNAL; under an outside tempo source the box is dimmed and SET disabled */
    {
        const int ain10 = m->ain_bpm > 0 ? (int)(m->ain_bpm * 10 + 0.5) : -1;
        if (PM_HAS(k, "p0370_bpmnumbar")) { if (ain10 >= 0) ch->show = 0; else if (m->ain_dim) ch->opacity = 40; return; }
        if (PM_HAS(k, "f_7_p0375") || PM_HAS(k, "f_8_p0375") || PM_HAS(k, "f_9_p0375")) {
            const int i = PM_HAS(k, "f_7_") ? 0 : PM_HAS(k, "f_8_") ? 1 : 2;
            if (ain10 < 0 || (i == 0 && ain10 < 1000)) { ch->show = 0; return; }
            ch->pic = bpmnum(i == 0 ? ain10 / 1000 % 10 : i == 1 ? ain10 / 100 % 10 : ain10 / 10 % 10);
            if (m->ain_dim) ch->opacity = 40;
            return;
        }
        if (PM_HAS(k, "f_2_p0395_bpmdot")) { if (ain10 < 0) ch->show = 0; else if (m->ain_dim) ch->opacity = 40; return; }
        if (PM_HAS(k, "f_2_p0385_bpmnums")) { if (ain10 < 0) { ch->show = 0; return; } ch->pic = bpmnums(ain10 % 10); if (m->ain_dim) ch->opacity = 40; return; }
        if (PM_HAS(k, "p0322_audioinputbpm")) return;                             /* the label stays (cap2_pop_dinmidi) */
        if (PM_HAS(k, "p0323_set") || !strcmp(k, "bt_4_p0001_genbtn")) {
            if (!strcmp(k, "bt_4_p0001_genbtn") && m->ain_set_lit) ch->state = "2slc";
            if (ain10 < 0 || m->ain_dim) ch->opacity = 40;                    /* SET (body + text) dim while unavailable (stock) */
            return;
        }
    }
    if (PM_HAS(k, "p0173_reset") && (!m->nudge_active || m->ext == 1)) { ch->opacity = 40; return; }   /* not available: grey */
    if (p->kind == P_TEXT) {                                                   /* title */
        ch->text = "BPM/QUANTIZE"; ch->text_size = BPMQ_TITLE_SIZE; ch->text_xscale = 90; ch->text_base = BPMQ_TITLE_BASE;
        ch->text_align = 1; ch->text_color = TEXT_011;
        return;
    }
    if (p->kind == P_F && PM_HAS(k, "_p0375_bpmnum0")) {                          /* BPM 3 digits + SWING 3 digits */
        int i = p->index - 1, bpm10 = (int)(m->bpm * 10 + 0.5), d;
        if (i < 3) {
            d = i == 0 ? bpm10 / 1000 % 10 : i == 1 ? bpm10 / 100 % 10 : bpm10 / 10 % 10;
            if (i == 0 && bpm10 < 1000) { ch->show = 0; return; }
        } else {
            d = i == 3 ? m->swing / 100 % 10 : i == 4 ? m->swing / 10 % 10 : m->swing % 10;
            if ((i == 3 && m->swing < 100) || (i == 4 && m->swing < 10)) { ch->show = 0; return; }
        }
        ch->pic = bpmnum(d);
        return;
    }
    if (PM_HAS(k, "f_1_p0385_bpmnums0")) { ch->pic = bpmnums((int)(m->bpm * 10 + 0.5) % 10); return; }
    if (PM_HAS(k, "selectcursor") || PM_HAS(k, "guidev") || PM_HAS(k, "guidebase")) {   /* white frame + guide on the focused box */
        if (m->focus != p->index - 1) ch->show = 0;                          /* [bpmkey] KEY focused: neither */
        return;
    }
    if (p->kind == P_OT && (PM_HAS(k, "p0022_indicatorl") || PM_HAS(k, "p0023_indicatorc") || PM_HAS(k, "p0024_indicatorr")) && p->y > 300) {
        /* QUANTIZE: indicator lit over the chosen value (OFF=l, 1/32..1/8T = c 1..4, 1/8 = r) */
        int which = PM_HAS(k, "p0022") ? 0 : PM_HAS(k, "p0024") ? 5 : p->index;
        ch->state = which == m->quantize ? "on" : "off";
        return;
    }
    if (p->kind == P_OT && PM_HAS(k, "p0021_indicator")) { ch->state = m->metronome ? "on" : "off"; return; }   /* [system] metronome */
    if (p->kind == P_BT && p->y > 340) {                                       /* QUANTIZE buttons */
        int which = PM_HAS(k, "p0002") ? 0 : PM_HAS(k, "p0004") ? 5 : p->index;
        ch->state = "1nrm";                                                    /* stock: only the indicator shows the choice */
        (void)which;
        return;
    }
    if (p->kind == P_BT && p->y > 250 && p->x >= 313 && p->x < 620) {         /* NUDGE < RESET > */
        int which = PM_HAS(k, "p0002") ? -1 : PM_HAS(k, "p0004") ? 1 : 0;
        ch->state = m->nudge && which == m->nudge ? "2slc" : "1nrm";
        return;                                                                /* (DIN / USB MIDI: arrows + RESET dim) */
    }
    if (PM_HAS(k, "bt_5_p0001_genbtn")) { ch->state = m->tap_lit ? "2slc" : "1nrm"; return; }   /* (DIN / USB MIDI: label dim) */
}

static void bq_text(emit_fn emit, void *ectx, const char *s, int x, int y, int w, int h, int size, uint32_t argb)
{
    draw_op_t o;
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = s; o.x = x; o.w = w; o.h = h; o.y = y + (h + size * 7 / 10) / 2; o.clip_y = y;
    o.align = 1; o.size = size; o.xscale = 90; o.argb = argb; o.ellipsis = 1;
    emit(ectx, &o);
}
int BPMQ_KEY_CODE_SIZE = 34, BPMQ_KEY_NAME_SIZE = 15;
/* [bpmkey] the KEY box (510,128 113x98, framebase as BPM / SWING) and A/B, OFF (stock genbtn, 629 74x46 each) */
static void bq_key(bpmq_model_t *m, emit_fn emit, void *ectx)
{
    static const short R1[6][3] = {{98, 117, 111}, {243, 117, 111}, {362, 117, 53}, {449, 117, 53}, {510, 117, 80}, {623, 117, 80}};
    static const short R2[6][3] = {{313, 117, 43}, {390, 117, 43}, {441, 117, 43}, {518, 117, 43}, {569, 117, 50}, {653, 117, 50}};   /* [djkey] */
    const uint32_t lab = 0xff5a6973u, dim = 0xff4a5055u, wht = 0xffffffffu;
    const int pd = bq_wide(m) == 2;
    const short (*R)[3] = pd ? R2 : R1;
    int i;
    for (i = 0; i < 6; i++) fill(emit, ectx, R[i][0], R[i][1], R[i][2], 1, skin_color(4));
    if (pd) {                                                  /* [djkey] KEY 569,128 134x62; LINK / A/B / OFF 42x32 at y 194 */
        static const char *bl[3] = {"LINK", "A/B", "OFF"};
        bq_text(emit, ectx, "KEY", 619, 112, 34, 11, 12, lab);
        skin_sliced("p0356_framebase", "1nrm", 569, 128, 134, 62, emit, ectx);
        if (m->focus == 2) skin_sliced("p1064_selectcursor", NULL, 568, 127, 136, 64, emit, ectx);
        if (m->key_code) {
            bq_text(emit, ectx, m->key_code, 571, 128, 60, 62, 28, wht);
            bq_text(emit, ectx, m->key_name ? m->key_name : "", 629, 128, 72, 62, 13, 0xffb9bec5u);
        } else bq_text(emit, ectx, m->key_link ? "- -" : "OFF", 569, 128, 134, 62, 24, 0xff8a9095u);
        for (i = 0; i < 3; i++) {
            const int x = 569 + 46 * i;
            if (i == 0 && !m->key_link_ok) continue;                 /* [switches] no LINK */
            skin_sliced("p0001_genbtn", "1nrm", x, 194, 42, 32, emit, ectx);
            fill(emit, ectx, x + 5, 197, 32, 3, i == 0 && m->key_link ? 0xffffffffu : 0xff2a3034u);   /* LINK: lit indicator (as QUANTIZE) */
            bq_text(emit, ectx, bl[i], x, 194, 42, 32, 12, i == 0 || m->key_code ? wht : dim);
        }
        return;
    }
    bq_text(emit, ectx, "KEY", 590, 112, 33, 11, 12, lab);
    skin_sliced("p0356_framebase", "1nrm", 510, 128, 113, 98, emit, ectx);
    if (m->focus == 2) skin_sliced("p1064_selectcursor", NULL, 509, 127, 115, 100, emit, ectx);
    if (m->key_code) {
        bq_text(emit, ectx, m->key_code, 510, 136, 113, 52, BPMQ_KEY_CODE_SIZE, wht);
        bq_text(emit, ectx, m->key_name ? m->key_name : "", 512, 188, 109, 26, BPMQ_KEY_NAME_SIZE, 0xffb9bec5u);
    } else bq_text(emit, ectx, "OFF", 510, 128, 113, 98, 30, 0xff8a9095u);
    skin_sliced("p0001_genbtn", "1nrm", 629, 128, 74, 46, emit, ectx);
    skin_sliced("p0001_genbtn", "1nrm", 629, 180, 74, 46, emit, ectx);
    bq_text(emit, ectx, "A/B", 629, 128, 74, 46, 16, m->key_code ? wht : dim);
    bq_text(emit, ectx, "OFF", 629, 180, 74, 46, 16, m->key_code ? wht : dim);
}

void bpmq_walk(bpmq_model_t *m, emit_fn emit, void *ectx)
{
    if (!m->overlay) home_walk(m->home, emit, ectx);
    skin_walk("250_2", 0, 0, bq_decide, m, emit, ectx);
    bq_wide_hit = bq_wide(m);
    if (bq_wide_hit) bq_key(m, emit, ectx);
    {   /* [uipolish] stock (bpm_quantize_popup.png) draws the label rules of NUDGE (ds_1/2), SWING (ds_5/6) and QUANTIZE
         * (ds_7/8) over the popup base; LS_L_250_2 lists them before ft_1_p0352_popupbasetitle, so our walk drew the base
         * over them. Drawn here on top (c004, 1 px). */
        static const short L[6][3] = {{313, 244, 125}, {486, 244, 125}, {511, 117, 73}, {630, 117, 73}, {97, 342, 270}, {433, 342, 270}};
        int i;
        for (i = 0; i < 6; i++) {
            draw_op_t o;
            if (bq_wide_hit && (i == 2 || i == 3)) continue;   /* [bpmkey] SWING's rules: bq_key */
            memset(&o, 0, sizeof o);
            o.kind = OP_FILL; o.x = L[i][0]; o.y = L[i][1]; o.w = L[i][2]; o.h = 1; o.argb = skin_color(4);
            emit(ectx, &o);
        }
    }
}

int bpmq_hit(int x, int y)
{
    static const struct { int x, y, w, h, id; } T[] = {
        {711, 46, 34, 36, 20}, {98, 126, 208, 103, 1}, {313, 128, 192, 98, 2}, {511, 128, 192, 98, 3},
        {313, 254, 98, 64, 4}, {413, 254, 98, 64, 5}, {513, 254, 98, 64, 6}, {631, 254, 72, 64, 7},
        {97, 352, 100, 64, 10}, {199, 352, 99, 64, 11}, {300, 352, 99, 64, 12}, {401, 352, 99, 64, 13},
        {502, 352, 99, 64, 14}, {603, 352, 100, 64, 15},
        {211, 261, 75, 50, 9}};                                                         /* [integrate] AUDIO INPUT BPM SET */
    static const struct { int x, y, w, h, id; } W[] = {                                 /* [bpmkey] the top row with KEY */
        {98, 126, 88, 103, 1}, {194, 128, 160, 98, 2}, {362, 128, 140, 98, 3}, {510, 128, 113, 98, 16},
        {629, 128, 74, 46, 17}, {629, 180, 74, 46, 18}};
    static const struct { int x, y, w, h, id; } P[] = {                                 /* [djkey] PRO DJ LINK layout */
        {313, 128, 120, 98, 2}, {441, 128, 120, 98, 3}, {569, 128, 134, 62, 16},
        {569, 194, 42, 32, 19}, {615, 194, 42, 32, 17}, {661, 194, 42, 32, 18}};
    size_t i;
    if (bq_wide_hit == 2 && y < 240 && x >= 300) {
        for (i = 0; i < sizeof P / sizeof P[0]; i++)
            if (sp16_in(x, y, P[i].x, P[i].y, P[i].w, P[i].h)) return P[i].id;
        if (sp16_in(x, y, 711, 46, 34, 36)) return 20;
        return 0;
    }
    if (bq_wide_hit == 1 && y < 240) {
        for (i = 0; i < sizeof W / sizeof W[0]; i++)
            if (sp16_in(x, y, W[i].x, W[i].y, W[i].w, W[i].h)) return W[i].id;
        if (sp16_in(x, y, 711, 46, 34, 36)) return 20;
        return x >= 55 && x < 745 && y >= 45 ? 0 : -1;
    }
    for (i = 0; i < sizeof T / sizeof T[0]; i++)
        if (sp16_in(x, y, T[i].x, T[i].y, T[i].w, T[i].h)) return T[i].id;   /* [touch2] records the rect */
    return x >= 55 && x < 745 && y >= 45 && y < 436 ? 0 : -1;
}

/* ================= [generate] TRACK MENU > SEQUENCE > GENERATE (ours) =================
 * Sprites made here once and cached (white, tinted when drawn; the GPU uploads a picture on first use): arcs of a
 * circle centred on 12 o'clock (rings, hits, glow) placed with OP_IMAGE_XF turned about the ring centre, dots, a short
 * bar (roll ticks), and the warm glow behind the rings. */
#include <math.h>
#define GEN_CX 212
#define GEN_CY 246
static const uint32_t G_EMBER = 0xffff7a1au, G_CORE = 0xffffa866u,   /* [generate] lit hit: a brighter ember, not white */ G_ASH = 0xff5e544du, G_RING = 0xff2c2622u,
                      G_TXT = 0xfff3ede7u, G_DIM = 0xff8b8079u, G_GREY = 0xffa89a90u, G_FAINT = 0xff4a423du;
typedef struct { int r, span100, th10, blur; image_t im; int x0, y0; } gen_arc_t;
static gen_arc_t gen_arcs[384];
static int gen_narcs;
static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
/* an arc of radius r (px), span (deg) centred on 12 o'clock, stroke th (px), round ends; blur > 0 = a soft glow
 * (gaussian sigma = blur px). x0, y0 = its top-left relative to the circle centre. */
static const gen_arc_t *gen_arc(int r, float span, float th, int blur)
{
    const int sp = (int)(span * 100.0f + 0.5f), t10 = (int)(th * 10.0f + 0.5f);
    int i, x, y;
    for (i = 0; i < gen_narcs; i++) {
        const gen_arc_t *a = &gen_arcs[i];
        if (a->r == r && a->span100 == sp && a->th10 == t10 && a->blur == blur) return a;
    }
    if (gen_narcs >= (int)(sizeof gen_arcs / sizeof gen_arcs[0])) return NULL;
    {
        gen_arc_t *a = &gen_arcs[gen_narcs];
        const float h = span * 0.5f * 3.14159265f / 180.0f, pad = th * 0.5f + (float)blur * 3.0f + 2.0f;
        const float sx = (float)r * sinf(h < 1.5708f ? h : 1.5708f);
        const float ytop = -(float)r - pad, ybot = -(float)r * cosf(h < 3.14159f ? h : 3.14159f) + pad;
        const int x0 = (int)floorf(-sx - pad), x1 = (int)ceilf(sx + pad), y0 = (int)floorf(ytop), y1 = (int)ceilf(ybot);
        const float ex = (float)r * sinf(h), ey = -(float)r * cosf(h);
        a->r = r; a->span100 = sp; a->th10 = t10; a->blur = blur;
        a->x0 = x0; a->y0 = y0;
        a->im.w = x1 - x0; a->im.h = y1 - y0;
        a->im.px = calloc((size_t)a->im.w * (size_t)a->im.h, sizeof(uint32_t));
        if (!a->im.px) return NULL;
        for (y = 0; y < a->im.h; y++)
            for (x = 0; x < a->im.w; x++) {
                const float px = (float)(x0 + x) + 0.5f, py = (float)(y0 + y) + 0.5f;
                const float d = sqrtf(px * px + py * py), ang = atan2f(px, -py);
                float dist, al;
                if (fabsf(ang) <= h) dist = fabsf(d - (float)r);
                else {                                           /* round end: distance to the nearer end point */
                    const float qx = ang > 0 ? ex : -ex;
                    dist = sqrtf((px - qx) * (px - qx) + (py - ey) * (py - ey));
                }
                if (blur > 0) al = expf(-(dist * dist) / (2.0f * (float)(blur * blur))) * clampf(th * 0.5f + 1.0f - dist * 0.15f, 0, 1);
                else al = clampf(th * 0.5f + 0.5f - dist, 0, 1);
                if (al > 0.003f) a->im.px[y * a->im.w + x] = ((uint32_t)(al * 255.0f + 0.5f) << 24) | 0xffffffu;
            }
        gen_narcs++;
        return a;
    }
}
static const image_t *gen_dot(float rad)                              /* a filled dot, centre at w/2 */
{
    static struct { int r10; image_t im; } dots[16];
    static int nd;
    const int r10 = (int)(rad * 10.0f + 0.5f);
    int i, x, y, n;
    for (i = 0; i < nd; i++) if (dots[i].r10 == r10) return &dots[i].im;
    if (nd >= 16) return NULL;
    n = (int)ceilf(rad * 2.0f + 2.0f);
    dots[nd].r10 = r10; dots[nd].im.w = dots[nd].im.h = n;
    dots[nd].im.px = calloc((size_t)n * (size_t)n, sizeof(uint32_t));
    if (!dots[nd].im.px) return NULL;
    for (y = 0; y < n; y++) for (x = 0; x < n; x++) {
        const float dx = x + 0.5f - n * 0.5f, dy = y + 0.5f - n * 0.5f;
        const float al = clampf(rad + 0.5f - sqrtf(dx * dx + dy * dy), 0, 1);
        if (al > 0.003f) dots[nd].im.px[y * n + x] = ((uint32_t)(al * 255.0f + 0.5f) << 24) | 0xffffffu;
    }
    return &dots[nd++].im;
}
static const image_t *gen_glow_bg(void)                               /* the warm haze behind the rings */
{
    static image_t im;
    static unsigned gen;                                /* [assetsday] DAY: a light warm haze (the dark one muddied the ground) */
    if (!im.px || gen != skin_generation()) {
        const int n = 300, had = im.px != NULL;
        const uint32_t haze = skin_day() ? 0xffc89au : 0x2a1408u;
        int x, y;
        gen = skin_generation();
        im.w = im.h = n;
        if (!had) im.px = calloc((size_t)n * (size_t)n, sizeof(uint32_t));
        if (!im.px) return NULL;
        for (y = 0; y < n; y++) for (x = 0; x < n; x++) {
            const float dx = (x + 0.5f - n * 0.5f) / (n * 0.5f), dy = (y + 0.5f - n * 0.5f) / (n * 0.5f);
            const float q = 1.0f - (dx * dx + dy * dy);
            im.px[y * n + x] = q > 0 ? ((uint32_t)(q * q * 0.35f * 255.0f) << 24) | haze : 0;
        }
        if (had) skin_image_dirty(&im);
    }
    return &im;
}
static void gen_xf(emit_fn emit, void *ectx, const image_t *im, int x, int y, float deg, uint32_t tint, int opacity)
{
    draw_op_t o;
    if (!im) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_IMAGE_XF; o.im = im; o.x = x; o.y = y; o.w = im->w; o.h = im->h; o.opacity = opacity; o.tint = tint;
    o.angle = deg; o.px = GEN_CX; o.py = GEN_CY;
    emit(ectx, &o);
}
static void gen_img(emit_fn emit, void *ectx, const image_t *im, int x, int y, uint32_t tint, int opacity)
{
    draw_op_t o;
    if (!im) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_IMAGE; o.im = im; o.x = x; o.y = y; o.w = im->w; o.h = im->h; o.opacity = opacity; o.tint = tint;
    emit(ectx, &o);
}
static void gen_text(emit_fn emit, void *ectx, const char *t, int x, int base, int w, int size, int align, uint32_t argb)
{
    draw_op_t o;
    if (!t || !t[0]) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = t; o.x = x; o.y = base; o.w = w; o.h = size + 6; o.align = align; o.size = size; o.xscale = 92; o.argb = argb;
    emit(ectx, &o);
}
static int gen_radius(const gen_model_t *m, int i)
{
    const int gap = m->nrings <= 4 ? 24 : (130 - 44) / (m->nrings - 1);
    return 130 - i * gap;
}
static void gen_place(int r, float deg, float *x, float *y)
{
    const float a = deg * 3.14159265f / 180.0f;
    *x = GEN_CX + r * sinf(a); *y = GEN_CY - r * cosf(a);
}
void gen_walk_rings(gen_model_t *m, emit_fn emit, void *ectx)
{
    int i, k;
    fill(emit, ectx, GEN_RING_X, GEN_RING_Y, GEN_RING_W, GEN_RING_H, 0xff000000u);
    { const image_t *g = gen_glow_bg(); if (g) gen_img(emit, ectx, g, GEN_CX - 150, GEN_CY - 150, 0, 100); }
    for (i = 0; i < m->nrings; i++) {
        const gen_ring_t *rg = &m->ring[i];
        const int R = gen_radius(m, i), me = i == m->sel, n = rg->n < 1 ? 1 : rg->n > GEN_MAXN ? GEN_MAXN : rg->n;
        const float w = 360.0f / n, turn = rg->pos / n * 360.0f;     /* the ring turns: the current step under 12 o'clock */
        const gen_arc_t *hair = gen_arc(R, 15.5f, 1.0f, 0);
        char num[4];
        int hot = 0;                                                 /* [assetsday] a lit hit under 12 o'clock: under the number */
        if (hair) for (k = 0; k < 24; k++) gen_xf(emit, ectx, &hair->im, GEN_CX + hair->x0, GEN_CY + hair->y0, k * 15.0f, G_RING, 100);
        for (k = 0; k < n; k++) {
            const unsigned char g = rg->cyc[k];
            const float deg = k * w - turn;
            float d = fmodf(deg, 360.0f); if (d > 180) d -= 360; if (d < -180) d += 360;
            {
                const int near = fabsf(d) < w * 0.6f;
                float x, y;
                gen_place(R, deg, &x, &y);
                if (me && m->combine && rg->cyc[k] == 0 && m->own[k]) {     /* MASK / ADD: the track's own step (outline) */
                    const image_t *o = gen_dot(3.4f), *c = gen_dot(2.2f);
                    if (o) gen_img(emit, ectx, o, (int)(x - o->w * 0.5f + 0.5f), (int)(y - o->h * 0.5f + 0.5f), m->combine == 1 ? G_EMBER : G_FAINT, 100);
                    if (c) gen_img(emit, ectx, c, (int)(x - c->w * 0.5f + 0.5f), (int)(y - c->h * 0.5f + 0.5f), 0xff000000u, 100);
                    continue;
                }
                if (g == 1 || g == 2) {
                    const int acc = g == 2;
                    const float th = me ? (acc ? 5.0f : 3.2f) : (acc ? 3.4f : 2.2f);
                    const float span = w * (acc ? 0.62f : 0.42f);
                    const int silent = me && m->combine == 2 && !m->own[k];      /* MASK: a hit with no own step */
                    uint32_t col = me ? G_EMBER : G_GREY;
                    const gen_arc_t *a = gen_arc(R, span, th, 0);
                    if (silent) {
                        const image_t *p = gen_dot(1.4f);
                        if (p) gen_img(emit, ectx, p, (int)(x - p->w * 0.5f + 0.5f), (int)(y - p->h * 0.5f + 0.5f), G_ASH, 100);
                        continue;
                    }
                    if (near) {
                        const gen_arc_t *gl = gen_arc(R, span, th + 3.0f, 3);   /* a soft, tight flare */
                        if (gl) gen_xf(emit, ectx, &gl->im, GEN_CX + gl->x0, GEN_CY + gl->y0, deg, G_EMBER, 45);
                        col = G_CORE; hot = 1;
                    }
                    if (a) gen_xf(emit, ectx, &a->im, GEN_CX + a->x0, GEN_CY + a->y0, deg, col, me || near ? 100 : 75);
                    if (me && m->sq_on) {                               /* [eucsq] the squeeze this hit gets: a bead inside, bigger = tighter */
                        const image_t *b = gen_dot(1.0f + (m->sq[k] / 25) * 0.55f);
                        float bx, by;
                        gen_place(R - 10, deg, &bx, &by);
                        if (b) gen_img(emit, ectx, b, (int)(bx - b->w * 0.5f + 0.5f), (int)(by - b->h * 0.5f + 0.5f), G_TXT, 100);
                    }
                    if (rg->roll[k]) {                                  /* a roll: three fine radial ticks just outside */
                        const image_t *dt = gen_dot(0.8f);
                        int q, rr;
                        for (q = -1; q <= 1 && dt; q++)
                            for (rr = R + 7; rr <= R + 12; rr += 2) {
                                float tx, ty;
                                gen_place(rr, deg + q * (span / 3.0f), &tx, &ty);
                                gen_img(emit, ectx, dt, (int)(tx - dt->w * 0.5f + 0.5f), (int)(ty - dt->h * 0.5f + 0.5f), col, 100);
                            }
                    }
                } else if (g == 3) {
                    const image_t *p = gen_dot(2.3f);
                    if (p) gen_img(emit, ectx, p, (int)(x - p->w * 0.5f + 0.5f), (int)(y - p->h * 0.5f + 0.5f), me ? G_EMBER : G_GREY, 45);
                } else {
                    const image_t *p = gen_dot(1.1f);
                    if (p) gen_img(emit, ectx, p, (int)(x - p->w * 0.5f + 0.5f), (int)(y - p->h * 0.5f + 0.5f), G_ASH, 100);
                }
            }
        }
        snprintf(num, sizeof num, "%d", rg->track + 1);
        if (!m->quiet) {                                             /* [assetsday] it sits on the ring's glow (turned pictures) */
            draw_op_t o;
            memset(&o, 0, sizeof o);
            o.kind = OP_TEXT; o.text = num; o.x = GEN_CX - 40; o.y = GEN_CY - R + 4; o.w = 31; o.h = 16; o.align = 2; o.size = 10; o.xscale = 92;
            o.argb = me ? G_EMBER : G_DIM; o.on = hot ? (skin_day() ? skin_op_color(G_CORE, 0) : G_CORE) : 0;   /* [day2] grounds in the set's colours */
            emit(ectx, &o);
        }
    }
    for (k = 0; k < 17; k++) {                                       /* the strike line: ember, fading down */
        const int y = GEN_CY - 152 + k * 6;
        fill(emit, ectx, GEN_CX - 1, y, 2, 6, ((uint32_t)(170 - k * 10) << 24) | (G_EMBER & 0xffffff));
    }
    { const image_t *c = gen_dot(2.5f); if (c) gen_img(emit, ectx, c, GEN_CX - c->w / 2, GEN_CY - c->h / 2, G_EMBER, 100); }
    if (m->nrings == 0)
        gen_text(emit, ectx, "No track is generating yet", GEN_RING_X, GEN_CY + 4, GEN_RING_W, 14, 1, G_DIM);
}

/* panel geometry */
#define GP_X 440
static const struct { int x, y, w, h, id; } GEN_B[] = {
    {GP_X, 110, 70, 36, 1}, {GP_X + 74, 110, 70, 36, 2}, {GP_X + 152, 110, 190, 36, 3},
    {GP_X, 341, 61, 44, 4}, {GP_X + 65, 341, 61, 44, 5}, {GP_X + 130, 341, 61, 44, 6},
    {GP_X + 203, 341, 61, 44, 7}, {GP_X + 268, 341, 74, 44, 8}, {GP_X + 246, 184, 96, 36, 9}, {GP_X + 258, 286, 82, 48, 11}, {18, 36, 71, 50, 10}};
#define GEN_NB ((int)(sizeof GEN_B / sizeof GEN_B[0]))
static void gen_button(emit_fn emit, void *ectx, int i, const char *l1, const char *l2, int lit, int pressed, int dim)
{
    const int x = GEN_B[i].x, y = GEN_B[i].y, w = GEN_B[i].w, h = GEN_B[i].h;
    skin_sliced("p0001_genbtn", pressed ? "2slc" : "1nrm", x, y, w, h, emit, ectx);
    skin_sliced("p0021_indicator", lit ? "on" : "off", x + 6, y + 4, w - 12, 3, emit, ectx);
    if (l2) { gen_text(emit, ectx, l1, x, y + h / 2 + 2, w, 12, 1, dim ? 0xff5d666cu : 0xffffffffu); gen_text(emit, ectx, l2, x, y + h / 2 + 16, w, 12, 1, dim ? 0xff5d666cu : 0xffffffffu); }
    else gen_text(emit, ectx, l1, x, y + h / 2 + 9, w, 13, 1, dim ? 0xff5d666cu : 0xffffffffu);
}
void gen_walk(gen_model_t *m, emit_fn emit, void *ectx)
{
    int i;
    fill(emit, ectx, 0, 100, SCREEN_W, 291, 0xff000000u);
    pbdetail_walk_header(m->home, "p0080_titlesequence", emit, ectx);
    {   /* the crumbs: SEQUENCE greyed, then > GENERATE */
        const image_t *c1 = skin_picture("p0062_titletrackmenu_off"), *c2 = skin_picture("p0080_titlesequence_off");
        const int jx = 74 + (c1 ? c1->w : 101), sx = jx + 9;
        if (c2) {
            fill(emit, ectx, sx, 6, c2->w + 2, 22, 0xff000000u);
            pic_at(emit, ectx, "p0080_titlesequence_off", sx, 10, 0);
            pic_at(emit, ectx, "p0051_titlejoint", sx + c2->w + 2, 13, 0);
            gen_text(emit, ectx, "GENERATE", sx + c2->w + 14, 23, 200, 14, 0, 0xffffffffu);
        }
    }
    gen_walk_rings(m, emit, ectx);
    /* SOURCE + the rhythm picker */
    gen_button(emit, ectx, 0, "EUCLID", NULL, m->sel >= 0 && m->source == 0, m->pressed == 1, 0);
    gen_button(emit, ectx, 1, "RHYTHM", NULL, m->sel >= 0 && m->source == 1, m->pressed == 2, 0);
    if (m->sel >= 0 && m->source == 1) {
        const int x = GEN_B[2].x, y = GEN_B[2].y, w = GEN_B[2].w;
        int k;
        skin_sliced("p0001_genbtn", m->pressed == 3 ? "2slc" : "1nrm", x, y, w, 36, emit, ectx);
        gen_text(emit, ectx, m->rhythm, x + 12, y + 24, w - 40, 14, 0, 0xffffffffu);
        for (k = 0; k < 6; k++) fill(emit, ectx, x + w - 24 + k, y + 15 + k, 12 - 2 * k, 1, 0xffcfd6dau);   /* the drop-down mark */
    } else gen_text(emit, ectx, m->track_line, GEN_B[2].x, 133, 190, 12, 0, G_DIM);
    if (m->quiet) return;                                          /* a popup / list is over the panel */
    gen_text(emit, ectx, m->note, GP_X, 176, 342, 12, 2, G_DIM);
    if (m->sel < 0) return;
    {   /* the hits as type */
        char a[8], b[16];
        snprintf(a, sizeof a, "%d", m->big_k);
        snprintf(b, sizeof b, "in %d", m->big_n);
        gen_text(emit, ectx, a, GP_X - 3, 214, 120, 76, 0, G_TXT);
        gen_text(emit, ectx, b, GP_X + (m->big_k >= 10 ? 92 : 52), 214, 150, 28, 0, G_DIM);
    }
    {   /* the cycle laid flat */
        const gen_ring_t *rg = &m->ring[m->sel];
        const int n = rg->n < 1 ? 1 : rg->n > GEN_MAXN ? GEN_MAXN : rg->n, cur = ((int)rg->pos) % n;
        const float st = 342.0f / n;
        for (i = 0; i < n; i++) {
            const int x = GP_X + (int)(i * st + st * 0.5f);
            const unsigned char g = rg->cyc[i];
            if (m->combine && g == 0 && m->own[i]) { const uint32_t c = m->combine == 1 ? G_EMBER : G_FAINT; fill(emit, ectx, x - 2, 250, 4, 1, c); fill(emit, ectx, x - 2, 269, 4, 1, c); fill(emit, ectx, x - 2, 250, 1, 20, c); fill(emit, ectx, x + 1, 250, 1, 20, c); continue; }
            if ((g == 1 || g == 2) && !(m->combine == 2 && !m->own[i])) {
                const int hh = g == 2 ? 30 : 22;
                fill(emit, ectx, x - 1, 270 - hh, 3, hh, i == cur ? G_CORE : G_EMBER);
                if (rg->roll[i]) { int q; for (q = 0; q < 3; q++) fill(emit, ectx, x - 3, 270 - hh - 6 - q * 4, 7, 1, G_EMBER); }
            } else if (g == 3) fill(emit, ectx, x - 1, 260, 2, 10, 0x73ff7a1au);
            else fill(emit, ectx, x, 264, 1, 6, G_ASH);
        }
        if (m->sq_on) {                                            /* [eucsq] the arm: held from strong hit to strong hit */
            int at = -1, yy = 0;
            for (i = 0; i <= n; i++) {
                const int hit = i < n && (rg->cyc[i] == 1 || rg->cyc[i] == 2) && !(m->combine == 2 && !m->own[i]);
                const int x = i < n ? GP_X + (int)(i * st + st * 0.5f) : GP_X + 342;
                if (!hit && i < n) continue;
                if (at >= 0) fill(emit, ectx, at, yy, x - at, 2, G_TXT);
                if (hit) {
                    const int y1 = 268 - m->sq[i] * 28 / 100;
                    if (at >= 0 && y1 != yy) fill(emit, ectx, x, y1 < yy ? y1 : yy, 2, (y1 < yy ? yy - y1 : y1 - yy) + 2, G_TXT);
                    at = x; yy = y1;
                }
            }
        }
        fill(emit, ectx, GP_X, 276, 342, 1, G_RING);
    }
    for (i = 0; i < 4; i++) {   /* the value boxes (header style) */
        const int x = GP_X + i * 86, y = 286;
        fill(emit, ectx, x, y, 82, 48, 0xff3a4248u);
        fill(emit, ectx, x + 1, y + 1, 80, 46, 0xff1e2226u);
        gen_text(emit, ectx, m->val_label[i], x, y + 14, 82, 11, 1, 0xffa7b0b6u);
        fill(emit, ectx, x + 5, y + 19, 72, 24, 0xff050607u);
        gen_text(emit, ectx, m->val[i], x + 5, y + 37, 72, 16, 1, 0xffffffffu);
    }
    gen_button(emit, ectx, 8, "SQUEEZE", NULL, m->sq_on, m->pressed == 9, 0);   /* [eucsq] */
    if (m->sq_open) {                                              /* its settings are on the knobs: an ember frame */
        const int x = GEN_B[8].x, y = GEN_B[8].y, w = GEN_B[8].w, h = GEN_B[8].h;
        fill(emit, ectx, x, y, w, 1, G_EMBER); fill(emit, ectx, x, y + h - 1, w, 1, G_EMBER);
        fill(emit, ectx, x, y, 1, h, G_EMBER); fill(emit, ectx, x + w - 1, y, 1, h, G_EMBER);
    }
    gen_button(emit, ectx, 3, "REPLACE", NULL, m->combine == 0, m->pressed == 4, 0);
    gen_button(emit, ectx, 4, "ADD", NULL, m->combine == 1, m->pressed == 5, 0);
    gen_button(emit, ectx, 5, "MASK", NULL, m->combine == 2, m->pressed == 6, 0);
    gen_button(emit, ectx, 6, "LIVE", NULL, m->live, m->pressed == 7, 0);
    gen_button(emit, ectx, 7, "WRITE", "STEPS", 0, m->pressed == 8, !m->live);
}
int gen_hit(const gen_model_t *m, int x, int y)
{
    int i;
    for (i = 0; i < GEN_NB; i++)
        if (sp16_in(x, y, GEN_B[i].x, GEN_B[i].y, GEN_B[i].w, GEN_B[i].h)) {
            if (GEN_B[i].id >= 4 && GEN_B[i].id != 10 && m->sel < 0) return 0;
            if (GEN_B[i].id == 11 && !m->sq_open) return 0;
            if (GEN_B[i].id == 3 && (m->sel < 0 || m->source != 1)) return 0;
            return GEN_B[i].id;
        }
    if (sp16_in(x, y, GEN_RING_X, GEN_RING_Y, GEN_RING_W, GEN_RING_H)) {   /* the ring nearest the touch */
        const float d = sqrtf((float)((x - GEN_CX) * (x - GEN_CX) + (y - GEN_CY) * (y - GEN_CY)));
        int best = -1; float bd = 14.0f;
        for (i = 0; i < m->nrings; i++) { const float e = fabsf(d - gen_radius(m, i)); if (e < bd) { bd = e; best = i; } }
        if (best >= 0) return 20 + best;
    }
    return 0;
}
int gen_boxes(const gen_model_t *m, int box[][5], int max)
{
    int n = 0, i;
    for (i = GEN_NB - 1; i >= 0 && n < max; i = i == GEN_NB - 1 ? 0 : i + 1) {
        if ((GEN_B[i].id == 3 && (m->sel < 0 || m->source != 1)) || (GEN_B[i].id == 11 && (m->sel < 0 || !m->sq_open))) { if (i == GEN_NB - 2) break; continue; }
        box[n][0] = GEN_B[i].x; box[n][1] = GEN_B[i].y; box[n][2] = GEN_B[i].w; box[n][3] = GEN_B[i].h; box[n][4] = GEN_B[i].id;
        n++;
        if (i == GEN_NB - 2) break;
    }
    return n;
}
PM_CHECK(PM_WORDS * 32);                                              /* [optui] */
