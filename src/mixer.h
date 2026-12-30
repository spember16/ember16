/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* MIXER page (stock LS_L_260 + strips LS_L_261, private/ref/stock_pages/icon_mixer.png): 16 channel strips (S send /
 * P pan dials, fader marker, level meter, track number, selected strip framed), ANALOG FILTER SETTING, FX SETTING
 * MODE / TYPE, OUTPUT SETTING, SEND and MASTER meters; dock VOLUME PAN SEND AMOUNT | HEADPHONES SEND MASTER. */
#ifndef MIXER_H
#define MIXER_H
#include "home.h"

#define MIX_STRIP_X0 136              /* strip n at 136 + 33 n, y 105, 33x283 */
#define MIX_STRIP_W 33
#define MIX_STRIP_Y 105
#define MIX_STRIP_H 283
#define MIX_METER_H 189               /* strip meter rows 61..249 (strip-relative) */

typedef struct {
    home_model_t *home;               /* header + selected track (= selected strip) */
    int vol[16], pan[16], send[16];   /* 0..127, -64..64, 0..127 */
    int mute[16], solo[16];
    float meter[16][2], peak[16][2];  /* strip meters in pixels 0..189, L R */
    float send_meter[2], send_peak[2];/* SEND bus meter 0..238 (no send bus yet: stays 0) */
    int master, headphones, sendvol;  /* ProjectData masterVolume / headphoneVolume / sendTrackVolume 0..127 */
    int master_max;                   /* [masterpage] 127, or 100 (0 dB) while the MASTER chain is ON: the knob shows MAX there */
    int filter;                       /* ANALOG FILTER SETTING: -1 MASTER, 0..15 TRACK n */
    int fx_mode;                      /* FX SETTING MODE: 0 SEND, 1 MASTER */
    int fx_type;                      /* FX SETTING TYPE: index into p1311_none .. p1329_trans */
    const char *fx_text;              /* [busfx] TYPE as text (an effect stock has no picture for), NULL = the picture */
    knob_view_t knob[6];              /* the dock (filled by the page) */
    /* [mixout] OUTPUT SETTING (stock LS_L_264, private/ref/stock_pages/mixout/u_output.png) */
    int assign[16];                   /* per track: chnum picture 1..13 (1 "1" .. 12 "7-8", 13 "--") */
    int assign_8ch;                   /* ASSIGN MODE: 0 M+6CH, 1 8CH */
    const char *hp_cue;               /* HP CUE value text (MASTER, 3-4 ..) */
    float hp_meter[2], hp_peak[2];    /* HEADPHONES meter 0..238 */
    /* [mixout] FX SEND PRE / POST (ours, PRE = stock = default): POST tracks get a small marker left of their S dial;
     * shift_send = SHIFT held: the dock's SEND AMOUNT shows PRE / POST (SHIFT + knob 3 sets it) */
    int send_pre[16], shift_send;
    /* [midimixer] MIDI / AS-1 strips: the left bar = the last note's VELOCITY (mvel 0..127), the right bar = NOTES HELD
     * (segments, red while mstuck) instead of the L / R level */
    int midi[16], mheld[16], mstuck[16];
    float mvel[16];
    /* [busboth] BUS FX = BOTH (ours): both bus effects play. The MIXER then shows a "BOTH" badge right of the MODE label,
     * the TYPE box shows both effects ("S <send>" / "M <master>", the edited one = MODE brighter) and nothing is
     * greyed in MODE MASTER (the send plays). 0 = stock look. */
    int fx_both;
    const char *fx_send_name, *fx_master_name;
    /* [mixermotion] MOTION RECORD on the strips (docs/STEP_LOCKS.md 8.9; MIXER and OUTPUT SETTING). mtag[t][k] =
     * Sequencer::motionState of k 0 VOLUME / 1 PAN / 2 SEND: 0 none, 1 a lane (cyan "M"), 2 being recorded (+ a red
     * dot), 3 lane OFF (grey M), 4 taken over by the knob (dim M). The SEND / PAN "M" sits in the gap under its S / P
     * dial, the VOLUME "M" left of the meter's foot. mfollow[t] bit k: the lane plays and the fader / dial shows lane[t][k]
     * (VOLUME 0..127, PAN -64..64, SEND 0..127) in cyan instead of the track value. All 0 = the stock look. */
    int mtag[16][3], mfollow[16], lane[16][3];
} mixer_model_t;

void mixer_model_default(mixer_model_t *m, home_model_t *home);
void mixer_update_dock(mixer_model_t *m);           /* knob[] from the selected strip and the master values */
const image_t *mixer_meter_picture(int theme);         /* [optui] the strip meters', theme 0..2 (as home_meter_picture) */
void mixer_walk(mixer_model_t *m, emit_fn emit, void *ectx);
int mixer_strip_at(int x, int y);                   /* touch -> strip 0..15, -1 */
int mixer_hit_filter(int x, int y), mixer_hit_fx(int x, int y), mixer_hit_output(int x, int y);
int mixer_fx_index(const char *effect_type);        /* send/master FX effectType -> TYPE picture index */
float mixer_meter_px(float linear_peak);            /* level -> strip meter pixels 0..189 */
void mixer_strip_keys(const mixer_model_t *m, int keys[16]);   /* [opt A5] per strip: what its meter band shows */
void mixer_out_walk(mixer_model_t *m, emit_fn emit, void *ectx);   /* [mixout] OUTPUT SETTING page */
void mixer_out_update_dock(mixer_model_t *m);
int mixer_out_hit_mode(int x, int y), mixer_out_hit_cue(int x, int y);
void mixer_both_badge(int x, int y, const char *other, emit_fn emit, void *ectx);   /* [busboth] the amber "BOTH" badge
                                                    * (30x14 at x,y); other != NULL: that text in grey, right-aligned below */
void mixer_motion_rects(int t, int k, int *x, int *y, int *w, int *h);   /* [mixermotion] where strip t's mark k draws
                                                    * (M + dot; tests: pure background without marks) */
#define MIX_BAND_Y (MIX_STRIP_Y + 55)  /* [opt A5] a strip's meter band (repainted when its key changes) */
#define MIX_BAND_H 200
#endif
