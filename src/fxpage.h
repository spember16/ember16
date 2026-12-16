/* [fxframe] FX pages (stock 1.60 look, skin-drawn):
 *  - the TRACK MENU with an FX tile focused + that slot's parameters in the dock (stock: first tap on FX1/FX2,
 *    private/ref/stock_pages/tm_fx1.png = FX1 NONE: empty dock);
 *  - the full FX page (second tap on the tile): LS_L_610 header row (effect icon + name, SELECT FX), six FX knobs
 *    (LS_L_616 at the LS_L_618 positions), the dock (LS_L_120); optional SYNC button (LS_L_611 position);
 *  - the SELECT FX picker popup (LS_L_190: 20-slot grid, icon p61NN_fxiconN_on/off + caption, select cursor).
 * No stock screenshot of the full page or the picker exists yet: both are built from the layouts (UNVERIFIED). */
#ifndef FXPAGE_H
#define FXPAGE_H
#include "sp16.h"
#include "home.h"
#include "trackmenu.h"
#include "listwin.h"                    /* [ui] list window maths */

typedef struct {
    int used;                     /* 0 = empty cell */
    char label_pic[32];           /* stock "parametername" picture, "" = label drawn as text */
    char label[24];
    int lockable;                 /* red label (step-lockable) vs grey */
    char value[24];
    float pos;                    /* 0..1 */
    int bipolar;                  /* gauge from the centre */
    int framed;                   /* a step lock is shown: stock's record frame around the label */
    int locked;                   /* [fxvis] the held step has a lock on this knob: red dot on the full page's knob */
    int shift_dot;                /* [fxvis] this knob position has a SHIFT-layer parameter: small dot under the knob */
    int lock_mode;                /* [locks] the held step's lock end mode on this knob: 0 STEP, 1 LATCH, 2 RING (tag) */
    int live_on;                  /* [modvis] the DSP uses another value now (LFO / ENV / AT / strip / lock / glide): */
    float live_pos;               /*          live_pos 0..1 = that value: marker on the knob ring / the dock bar */
    int motion;                   /* [motionrec] trackmenu_motion_tags state of this knob's lane */
    uint32_t vcolor;              /* [motionrec] value colour (0 default; cyan = the lane's value) */
} fxknob_t;

/* [fxvis] static response picture (EQs / filters) in the full page's empty middle area: dB per column, computed on
 * the UI thread from the parameter values when they change (fx/FxPageModel.h), drawn as stock's FX graph (LS_L_612:
 * c083 frame, c001 fill, c132 lines, 2 px curve in the track colour).
 * [uipolish] one rule for every graph (C5): stock's graph column x 330 .. 782 (2 BAND EQ / FILTER, LS_L_612), right
 * edge on the panel margin; the page's buttons / boxes keep the area left of it. */
#define FXCURVE_X 330
#define FXCURVE_Y 182
#define FXCURVE_W 452
#define FXCURVE_H 88
#define FXCURVE_DB 24.0f          /* +-24 dB from top to bottom */
#define FXCURVE_N (FXCURVE_W - 2) /* one value per inner column, 20 Hz .. 20 kHz (log) */

/* [fxstock2] stock's on-page controls (in the area under the title, knobs unchanged):
 *  FXCTL_EQ   2 BAND EQ (LS_L_612): BAND1 TYPE / BAND2 TYPE boxes -> list popups
 *  FXCTL_MMF  MULTI MODE FILTER (LS_L_613_1): TYPE box + SLOPE 12dB/Oct | 24dB/Oct pair
 *  FXCTL_LOFI LO-FI (firmware-built page, measured): FILTER TYPE box + PRE | POST pair + bracket to knobs 4-5
 *  FXCTL_COMP COMPRESSOR (LS_L_615_1): PEAK | RMS pair, SOFT KNEE, IN / GR / OUT meters (knob pictures 4-5 hidden)
 *  FXCTL_DUCK DUCKER (LS_L_614): SYNC, SOURCE box, SOURCE TRIGGER lamp, envelope graph (no knob pictures)
 *  FXCTL_LIM  [unitfix3] LIMITER (ours): the COMPRESSOR's IN / GR / OUT meters at knobs 4-5, no buttons; thr_db = where
 *             limiting starts on IN (CEILING - GAIN), gain_db = CEILING (marker on OUT)
 *  FXCTL_LIST [uipolish] list-type params of our effects / MIDI FX (user rule: a pick from a list = a page button that
 *             opens a drop-down, not a knob): boxes as 2 BAND EQ's (150x71 at y 184, text caption + value), left to
 *             right from x 17 (from 94 after a SYNC button), 4 px apart; their params leave the knob row */
enum { FXCTL_NONE, FXCTL_EQ, FXCTL_MMF, FXCTL_LOFI, FXCTL_COMP, FXCTL_DUCK, FXCTL_LIM, FXCTL_LIST };
/* fxpage_ctl_hit ids (FXHIT_L0 + i = list box i) */
enum { FXHIT_NONE, FXHIT_BOX1, FXHIT_BOX2, FXHIT_A, FXHIT_B, FXHIT_C, FXHIT_L0 = 8 };
#define FXLIST_MAX 4
typedef struct {
    const char *caption;          /* "MODE" */
    char value[24];               /* "SCALE" */
    int param;                    /* the page's param index (the caller's) */
} fxlist_t;
#define FXDUCK_X0 122             /* envelope graph: t = 0 column (stock_ducker.png) */
#define FXDUCK_W 660              /* columns 122 .. 781 */
#define FXDUCK_PTS (FXDUCK_W + 4) /* [uipolish] envelope points: every column + the exact breakpoints */
#define FXPOP_MAX 160                     /* [miditracks] 16 cut the MIDI CC (125), AS-1 PROGRAM (99), strip picker (146) lists */

typedef struct {
    home_model_t *home;
    trackmenu_model_t *tm;
    int slot;                     /* 0 FX1, 1 FX2, 2 FX3 */
    int full;                     /* 0 TRACK MENU + dock, 1 the full FX page */
    int fx_index;                 /* trackmenu FX table index of the type (icon), -1 = none (own icon / no icon) */
    const image_t *own_icon;      /* our effect's icon (57x57 picker art) when there is no stock one */
    const char *name;             /* "REVERB" */
    int has_sync, sync_on;        /* SYNC button (stock DELAY/CHORUS/.. pages) */
    fxknob_t knob[6];
    int shift_layer;              /* [fxvis] 0 = no SHIFT layer, 1 = the effect has one, 2 = it is shown (SHIFT held) */
    int curve_on;                 /* [fxvis] curve_db is valid: draw the response picture */
    int curve_x, curve_w;         /* [fxstock2] its box (0 = the default FXCURVE_X / FXCURVE_W); curve_n columns used */
    int curve_n;
    float curve_db[FXCURVE_N];
    /* [fxstock2] stock's page controls */
    int ctl;                      /* FXCTL_* */
    const char *box1, *box2;      /* value pictures in the boxes (p5602_lpf, p5801_track3 ..), NULL = text */
    char box1_text[16], box2_text[16];
    int sel_a, sel_b, sel_c;      /* MMF: a = 12dB lit, b = 24dB lit; LO-FI a PRE b POST; COMP a PEAK b RMS c SOFT KNEE */
    int knob_hidden;              /* bit k: knob picture k not drawn (COMP: 4, 5 under the meters; DUCKER: all) */
    int src_track;                /* DUCKER: source track 1..16, 0 = none */
    uint32_t src_color;
    int src_lit;                  /* DUCKER: the source just triggered (ours: lamp flash) */
    /* [uipolish] DUCKER envelope as a polyline: duck_x = column (0 .. FXDUCK_W - 1, float, ascending), duck_l = level 0
     * (none) .. 1 (DEPTH 100); the attack peak and the release end are exact points (a 30 ms attack is 2 columns) */
    int duck_n;
    float duck_x[FXDUCK_PTS], duck_l[FXDUCK_PTS];
    int n_list;                   /* [uipolish] FXCTL_LIST boxes */
    fxlist_t list[FXLIST_MAX];
    /* [unitfix3] TREMOLO / AUTO PAN: one LFO cycle in the curve box (lfo_a / lfo_b 0 top .. 1 bottom per column, lfo_b[0]
     * < 0 = no second line), the moving phase dot (lfo_dot 0..1, < 0 none); lfo_pan: AUTO PAN (L top, R bottom, centre line) */
    int lfo_on, lfo_pan;
    float lfo_a[FXCURVE_N], lfo_b[FXCURVE_N], lfo_dot;
    float m_in[2], m_out[2], m_gr;      /* COMPRESSOR meters, dB (shown, after ballistics) */
    float m_hold_in[2], m_hold_out[2];  /* peak hold lines, dB */
    float thr_db, gain_db;        /* COMPRESSOR threshold marker on IN, make-up gain marker on OUT */
    /* list popup (stock: title bar, rows HPF / LPF ..; selector turns the cursor, press sets) */
    int pop_open, pop_n, pop_cursor, pop_value, pop_top;
    const char *pop_title;
    const char *pop_items[FXPOP_MAX];
    const char *const *pop_items_ext;   /* [midiguides] non-NULL: rows from here (any count: MIDI guide lists) */
    const unsigned char *pop_hdr;       /* [tidy2] non-NULL: 1 = a group header row (stock's lighter listsubtitle) */
    /* [plugintype] non-NULL: per row a right-aligned second column (the SELECT PLUGIN kind: "INSTRUMENT"), NULL / "" none;
     * pop_flag bit 0 = a disabled row (dim text, the cursor skips it: the caller tags it), bit 1 = a warning row (dim name,
     * the right column in amber: "BLOCKED - TAP TO RETRY") */
    const char *const *pop_right;
    const unsigned char *pop_flag;
    /* [mixout] MIXER > MASTER/SEND FX (stock LS_L_610 with its MASTER | SEND radio): bus = 1 shows the radio, the
     * normal header (mixer icon lit) instead of the track box, the crumbs MIXER > MASTER/SEND FX; bus_master = MASTER lit */
    int bus, bus_master;
    /* [midifx] MIDI FX pages: own_tab = the dock tab / crumb text ("MIDI FX1"), drawn as FX3's; tm_focus = the TRACK MENU
     * tile shown focused (0 = from slot) */
    const char *own_tab;
    int tm_focus;
    const char *info[2];          /* [midifx] info[0]: one short CAPS status line right of the page's boxes (UI_STYLE: no
                                   * help prose), NULL = none; info[1] is not drawn any more [uipolish] */
    /* [fxpageanim] the full page's moving picture in the curve box (docs/FX_PAGE_ANIM.md), from the same per-effect
     * inputs as the TRACK MENU icons (juce/app/fx/FxAnimState.h): anim_kind = FXA_* (src/fxanim.h), 0 = none.
     * anim_play 0 = the still frame (transport stopped: phase 0, nothing lit). anim_a[] = the icon state's settings;
     * anim_a[5] = the track's level (0..1); anim_beat = one beat in s; anim_tap[k] = echo k's light 0..1 */
    int anim_kind, anim_sub, anim_play;      /* anim_sub (FXA_MOD): 0 CHORUS, 1 FLANGER, 2 PHASER */
    float anim_ph, anim_live, anim_t, anim_beat, anim_a[6], anim_tap[8];
    /* [fxpageanim] TRANSIENT: the last FXANIM_HN frames (oldest first): the track's level 0..1 and the shaper's gain
     * -1..1 (+ = attack boost); IN / OUT meters (dB, the COMPRESSOR's bars) in the free knob slot */
#define FXANIM_HN 90
    int anim_hn;
    float anim_hl[FXANIM_HN], anim_hg[FXANIM_HN];
    float anim_in_db[2], anim_out_db[2], anim_in_hold[2], anim_out_hold[2];
    const char *freeze_btn;       /* [freeze] full page: a button with this text at 479,115 150x57 (FREEZE TO PATTERN), NULL = none */
    int freeze_dim;               /* [uipolish] the button is disabled (no MIDI FX on the track): dimmed, inert */
} fxpage_model_t;
/* [modvis] screen boxes the live parts repaint: knob k of the full page, dock bar k, the curve / LFO box, the meters,
 * the DUCKER graph (x, y, w, h) */
void fxpage_knob_box(const fxpage_model_t *m, int k, int r[4]);
void fxpage_dockbar_box(int k, int r[4]);
void fxpage_curve_box(const fxpage_model_t *m, int r[4]);
int fxpage_hit_busmode(int x, int y);     /* [mixout] 0 none, 1 MASTER, 2 SEND (bus page radio) */

float fxcurve_hz(int i);          /* [fxvis] frequency of curve column i (0 .. FXCURVE_N - 1) */

void fxpage_walk(fxpage_model_t *m, emit_fn emit, void *ectx);
void fxpage_pop_walk(fxpage_model_t *m, emit_fn emit, void *ectx);   /* [fxstock2] the list popup, over the page */
int fxpage_hit_back(int x, int y);        /* full page: back icon */
int fxpage_hit_selectfx(int x, int y);    /* full page: SELECT FX */
int fxpage_hit_freeze(int x, int y);      /* [freeze] full page: the freeze_btn button */
int fxpage_hit_sync(int x, int y);        /* full page: SYNC */
int fxpage_ctl_hit(const fxpage_model_t *m, int x, int y);   /* [fxstock2] FXHIT_* of the page controls (records sp16_hit) */
int fxpage_focus_boxes(const fxpage_model_t *m, int box[][5], int max);   /* [bigknob] selector walk items (fxpage.c) */
int fxpage_pop_row_at(const fxpage_model_t *m, int x, int y);/* popup row (absolute index), -1 inside elsewhere, -2 outside */
int fxpage_hit_sync_m(const fxpage_model_t *m, int x, int y);/* [fxstock2] SYNC at its per-page place (DUCKER 16,184 74x71) */

/* [fxapps] more tiles than one 20-cell grid: pages of 20 (stock layout on every page), arrows in the title bar */
#define FXPICK_PAGE 20
#define FXPICK_MAX 60
#define FXPICK_PREV (-3)          /* fxpicker_hit: the title bar's left arrow */
#define FXPICK_NEXT (-4)          /* right arrow */
typedef struct {
    int n;                        /* tiles (<= FXPICK_MAX) */
    int current;                  /* tile of the committed type (cursor), -1 none */
    int page;                     /* [fxapps] shown page (0 = first 20 tiles) */
    int page1;                    /* [fxvis] tiles on page 1 (stock's 11; later pages hold 20 each), 0 = 20 */
    unsigned char ours[FXPICK_MAX]; /* [fxvis] not a stock tile: small marker */
    const char *caption[FXPICK_MAX];
    int code[FXPICK_MAX];         /* stock picker code (icon p61(code+1)), -1 = own icon / none */
    const image_t *own_icon[FXPICK_MAX];
} fxpicker_model_t;

int fxpicker_pages(const fxpicker_model_t *m);
int fxpicker_page_of(const fxpicker_model_t *m, int tile);   /* [fxvis] the page that shows a tile */
void fxpicker_walk(fxpicker_model_t *m, emit_fn emit, void *ectx);
int fxpicker_hit(const fxpicker_model_t *m, int x, int y);   /* tile index, -1 = inside the popup elsewhere, -2 = outside,
                                                               FXPICK_PREV / FXPICK_NEXT = page arrows */

/* our optional pictures: /root/data/sp16app_skin/<name>.png (cached; NULL when missing) */
const image_t *fx_own_picture(const char *name);
#endif
