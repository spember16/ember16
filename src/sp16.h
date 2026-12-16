/* sp16-app: our own TORAIZ SP-16 application. Shared declarations. */
#ifndef SP16_H
#define SP16_H
#include <stdint.h>
#include <stddef.h>

#define SCREEN_W 800
#define SCREEN_H 480

/* ---- images (png.c) ---- */
typedef struct { int w, h; uint32_t *px; } image_t;           /* 0xAARRGGBB, straight alpha */
image_t *png_decode(const uint8_t *d, size_t n);
image_t *png_load(const char *path);

/* ---- canvas (gfx.c): an opaque 0x00RRGGBB frame with a damage box ---- */
typedef struct { int x0, y0, x1, y1; } rect_t;                 /* half-open */
typedef struct {
    int w, h;
    uint32_t *px;
    rect_t dirty;                                              /* empty when x0 >= x1 */
} canvas_t;
canvas_t *canvas_new(int w, int h);
void canvas_damage(canvas_t *c, int x, int y, int w, int h);
void gfx_fill(canvas_t *c, int x, int y, int w, int h, uint32_t argb);
void gfx_frame(canvas_t *c, int x, int y, int w, int h, int t, uint32_t argb);
void gfx_blit(canvas_t *c, const image_t *im, int x, int y, int opacity, uint32_t tint);
void gfx_blit_tiled(canvas_t *c, const image_t *im, int x, int y, int w, int h, int opacity, uint32_t tint);
void gfx_blit_xf(canvas_t *c, const image_t *im, int x, int y, int opacity, uint32_t tint,
                 float angle, float px, float py, float arc_from, float arc_to);   /* OP_IMAGE_XF */
void gfx_blit_scaled(canvas_t *c, const image_t *im, int x, int y, int w, int h, int opacity, uint32_t tint);

/* ---- skin (skin.c): Pioneer's skin16, loaded from the unit at run time ---- */
enum part_kind { P_NONE, P_REF, P_FT, P_BT, P_OT, P_F, P_B, P_O, P_DA, P_DS, P_DF, P_TEXT };
typedef struct {
    enum part_kind kind;
    char key[96];        /* the part name after the prefix, e.g. "f_1_p1031_smpl" */
    char pic[64];        /* picture base, e.g. "p1031_smpl"; layout id for P_REF ("201"); "" otherwise */
    int index;           /* the number after the kind, e.g. 1 */
    int color;           /* P_DS / P_DF: colour id */
    int thick;           /* P_DF */
    int opacity, x, y, w, h;
} part_t;
typedef struct { char id[16]; int n; part_t *parts; } layout_t;

/* What a page decides for one part while drawing. */
typedef struct {
    int show;            /* 0 = skip */
    const char *pic;     /* picture base to use instead of part->pic (NULL = keep) */
    const char *state;   /* "1nrm", "2slc", "on", "off", ... (NULL = none) */
    const char *layout;  /* P_REF: layout file id to use, e.g. "201_1" (NULL = part's id, else "<id>_1") */
    uint32_t tint;       /* 0 = none, else 0xFFRRGGBB multiplies the picture */
    int opacity;         /* 0 = the layout's, else 1..100 */
    /* P_TEXT parts: the page sets text to draw it in the part's box (clipped to the box) */
    const char *text;
    int text_size, text_xscale, text_base, text_align;   /* pixel size, width %, baseline from box top, 0/1/2 */
    int text_inset;                                       /* left inset inside the box (px) */
    int text_trim;                                        /* [mixermotion] px taken off the box's right end (0 = none) */
    uint32_t text_color;
    int dy, dh;          /* [sys] move the part down by dy and grow it by dh (stock's popups sized to their lines) */
    int dx;              /* [uipolish] move the part right by dx (a wider picture centred on its frame) */
    int dw;              /* [bpmkey] grow a sliced part (FT / BT / OT) by dw (negative = narrower) */
} choice_t;
typedef void (*decide_fn)(void *ctx, const char *path, const part_t *p, choice_t *out);

int skin_init(const char *dir);                     /* .../Resource/skin16 */
layout_t *skin_layout(const char *id);              /* cached; "200" -> LS_L_200.csv */
extern void (*skin_miss_hook)(const char *name);   /* [uisweep] */
extern void (*skin_load_hook)(int kind, const char *name, int ok, int w, int h);   /* [ownskin] */
image_t *skin_picture(const char *name);            /* cached; "p0121_titlebase" -> picture/<name>.png, NULL if none */
uint32_t skin_color(int id);                        /* 0xAARRGGBB */

/* Draw operations: what to draw, independent of how (C canvas: render_c.c; JUCE Graphics: juce/HomeView). */
/* OP_IMAGE_XF ([merge] stock's rotated knob pictures): the picture placed at x,y (w,h = its size), turned by `angle`
 * degrees clockwise about the screen point (px, py), and, when arc_to > arc_from, only the part inside the pie from
 * arc_from to arc_to degrees (0 = 12 o'clock, clockwise) around (px, py) is drawn. opacity / tint as OP_IMAGE. */
enum op_kind { OP_FILL, OP_IMAGE, OP_TEXT, OP_IMAGE_XF };
typedef struct {
    enum op_kind kind;
    int x, y, w, h;          /* OP_IMAGE: w x h bigger than the picture means tiled; OP_TEXT: box, y = baseline */
    uint32_t argb;           /* OP_FILL colour / OP_TEXT colour */
    const image_t *im;       /* OP_IMAGE */
    int opacity;             /* OP_IMAGE, 1..100 */
    uint32_t tint;           /* OP_IMAGE, 0 = none */
    const char *text;        /* OP_TEXT */
    int align, size, xscale; /* OP_TEXT: 0 left / 1 centre / 2 right, pixel size, width percent */
    int clip_y;              /* OP_TEXT from a skin part: top of its box (text is clipped to x..x+w, clip_y..clip_y+h) */
    int ellipsis;            /* OP_TEXT: shorten with "..." to fit w */
    float angle, px, py;     /* OP_IMAGE_XF: rotation (degrees clockwise) about the screen point px, py */
    float arc_from, arc_to;  /* OP_IMAGE_XF: pie mask around px, py in degrees (0 = up, clockwise); none if to <= from */
} draw_op_t;
typedef void (*emit_fn)(void *ectx, const draw_op_t *op);
void skin_walk(const char *layout_id, int x, int y, decide_fn fn, void *ctx, emit_fn emit, void *ectx);
/* [modmatrix] the HOME header's fifth icon button, XY (skin.c): on = five 52 px buttons, lit = the XY page is shown */
extern int skin_header_xy, skin_header_xy_lit;
/* one sliced/tiled skin picture (9-, 3- or 1-piece) filling x,y,w,h, e.g. ("p0411_genlist", "2slc", ...) */
void skin_sliced(const char *base, const char *state, int x, int y, int w, int h, emit_fn emit, void *ectx);
void render_c(void *canvas, const draw_op_t *op);        /* emit_fn for a canvas_t (render_c.c) */

/* ---- text (text.c) ---- */
int text_init(const char *ttf);
int text_width(const char *str, int size);
void text_set_xscale(int pct);
void text_clip(int x, int y, int w, int h);   /* 0 size = no clip */
void text_draw(canvas_t *c, const char *str, int x, int y, int w, int align, int size, uint32_t rgb);
typedef struct { int w, h, left, top; long adv26; const uint8_t *bm; } text_glyph_t;     /* [gpu] */
int text_glyph(unsigned ch, int size, text_glyph_t *out);                                  /* [gpu] current xscale */

/* ---- panel (panel.c) ---- */
enum { PANEL_BUTTONS = 64 };
typedef struct {
    int ok;                        /* frames with a good CRC seen */
    uint8_t buttons[PANEL_BUTTONS];/* 1 = held, by button id (see panel.c) */
    int pad_pressure[16];          /* 10-bit */
    int pad_contact[16];
    int enc_delta[7];              /* summed since the last panel_take() */
    int enc_fast[7];               /* [tidy3] the same turns through stock's acceleration (src/encaccel.h), summed */
    int enc_fast_n[7];             /* [knobfiles] how many accelerated events (stock's didChangeEncoderValue calls) that sum has */
    int pots[3];
    int hp_level;                  /* [potfeel] pot 2 inverted + stock's 5-tap mean (potfilt.h), 0..1023 */
    int vol_level;                 /* [phonesknob] pot 1 after stock's filter + calibration (potfilt.h), 0..1023 */
    /* [pads] stock pad sensing per RX frame (padsense.h): on state, value 0..1023 now, and the press / release
     * events since the last panel_take() in order (pad | 0x80 = press, value = the press value) */
    uint8_t pad_on[16];
    uint16_t pad_value[16];
    int n_pad_events;
    struct { uint8_t pad, down; uint16_t value; } pad_events[32];
    /* [system] the touch panel's raw x / y per RX frame since the last panel_take() (RX 0x2c / 0x2e, big-endian, 0,0 =
     * untouched; the hardware's only touch source - the emulator sends touches to X instead) */
    int n_touch;
    struct { uint16_t x, y; } touch[16];
    /* [tracktypes] touch strip (/dev/cdc_spi2.0): newest value, position = & 0x7f (0 bottom .. 127 top), contact =
     * bit 15; frames = frames read so far (changes only); ok = the strip device is open */
    int strip_value, strip_frames, strip_ok;
} panel_state_t;
int panel_open(void);
void panel_take(panel_state_t *out);                /* copy the latest state, reset deltas */
void panel_set_vol_cb(void (*fn)(void *, int), void *ctx);   /* [phonesknob] pot 1 level changes, RX thread */
void panel_set_hp_cb(void (*fn)(void *, int), void *ctx);    /* [potfeel] pot 2 (HP CUTOFF) every frame, RX thread */
void panel_set_rgb(int channel, int r, int g, int b);   /* channel 0..15 steps, 16..31 pads; 0..74 */
void panel_set_mono(int channel, int on);
void panel_set_mono_level(int channel, int level);       /* [pads] 0 off, 1 dim, 2 full (stock dim flag) */
void panel_close(void);
void panel_set_brightness(int level);
void panel_request_hard_mute(unsigned magic);           /* [grainpower] TX 0x66 bit 0 = HARD MUTE (stock, before standby) */
unsigned panel_tx_frames(void);                          /* [grainpower] frames sent so far */
void panel_request_standby(unsigned magic);            /* [system] TX 0x67 bit 0 (power cut!); magic 0x53544259 */                   /* [system] 1..4 = DIMMED 3 .. NORMAL (TX 0x6e) */
const char *panel_button_name(int id);
/* [pads] pad sensing settings (stock PAD CURVE -3..3, PAD THRESHOLD 1..16, PAD SENSITIVITY 1..16) and the unit's
 * calibration values (CALIB_VALUE_PAD1..16); callable any time */
void panel_set_pad_sense(int curve, int threshold, int sensitivity, const int calib[16]);
void panel_probe_enable(int on);                       /* [dsfprobe] opt-in RX byte probe (src/panelprobe.h) */
int panel_probe_take(void *pprobe_out, int reset);      /* [dsfprobe] copy the probe (pprobe_t), start a new window; 0 = none yet */
int panel_stats_line(char *buf, int len);              /* [unitfix] reader counters since the last call (log line) */

/* ---- audio (audio.c) ---- */
typedef void (*audio_render_fn)(void *ctx, float *left, float *right, int frames);
int audio_open(void);
void audio_set_renderer(audio_render_fn fn, void *ctx);   /* called on the audio thread every 64 frames */
void audio_set_tone(int on, float freq, float level);
long audio_xruns(void);
/* [unitfix] ALSA period setting (before audio_open; 64 / 128 / 256 frames, 2..4 periods) + the per-block profile */
void audio_set_period(int period, int periods);
int audio_period(void), audio_periods(void);
#define AUDIO_STAGES 4                                   /* prep, seq, mix, post (Engine::process) */
void audio_stage(int stage);                             /* audio thread: time since the last mark -> stage */
void audio_set_profile(int on);                          /* audioProfile setting: per-track voice / FX times */
int audio_profile_tracks(void);
void audio_track_cost(int track, double voice_s, double fx_s);   /* audio thread */
void audio_set_playing(int on);                          /* audio thread, per block */
void audio_count_nan(int n);                             /* audio thread: samples flushed upstream (track level) */
int audio_stats_line(char *buf, int len);                /* UI: the 'audio:' alive line */
long audio_blocks(void);
void audio_close(void);
int audio_fade_out(int timeout_ms);                      /* [grainpower] standby: ramp the outputs to silence (~25 ms), keep
                                                          * the stream running; waits up to timeout_ms; 1 = silent */
/* [mixout] the second outputs, on the audio thread right after the renderer: main L/R may be changed (analog filter
 * MASTER route: the loop's return replaces it); ret = the filter loop's return (zeros without the loop); the callback
 * fills ph (PHONES, hw:ak4452audio,0) and send (into the filter, hw:ak4452audio,1 playback). Neither stream is linked
 * to the main one: a phones / loop error never stops the main output. */
typedef void (*audio_aux_fn)(void *ctx, float *left, float *right, const float *retL, const float *retR,
                             float *phL, float *phR, float *sendL, float *sendR, int frames);
void audio_set_aux(audio_aux_fn fn, void *ctx);
/* [testerfix] OUT 3-8 (OUTPUT SETTING OUT ASSIGN): called on the audio thread after render + aux with 6 float buffers
 * (logical outputs 0..5 = OUT 3 .. OUT 8); returns non-zero when it filled them. They go to the ak4458 slots of pair (2 - c/2) (unit: pairs mirrored, see audio.c [outmap])
 * (one 32-bit sample over two 16-bit slots, high word first, negated as MAIN): stock's graph wires its output buses
 * (OUT 3 = slots 0-1 assumed) and the polarity; docs/MIXOUT.md has the unit test. */
typedef int (*audio_outs_fn)(void *ctx, float *const *ch, int frames);
void audio_set_outs(audio_outs_fn fn, void *ctx);
void audio_enable_loop(int on);                      /* before audio_open: open the analog filter loop (hardware) */
int audio_phones_ok(void), audio_loop_ok(void);      /* streams that opened */
/* [unitfix3] the loop's return is live (ring primed, healthy: src/loopring.h); 0 = play the dry signal (watchdog) */
int audio_loop_live(void);
void audio_dsf_peaks(float out[4]);                   /* [dsfprobe] MAIN / PHONES / loop send / loop return peaks since the last call */
float audio_over_peak(void);                         /* [unitfix3] OVER lamp: main out / filter send peak since the last call */
void audio_loop_stats(int *fill, long *under, long *drop, long *dead, long *falls, float *send_pk, float *ret_pk);
long audio_aux_errors(void);
/* [sampling] LINE IN capture (hw:ak4452audio,0, 2 ch float, own thread, lock-free ring to the audio thread) */
int audio_capture_open(void);
int audio_capture_ok(void);
long audio_capture_xruns(void);
long audio_capture_glitches(void);                           /* underrun pads + latency drops */
int audio_capture_pull(float *l, float *r, int n);           /* audio thread: n frames (silence-padded); returns real */
void audio_capture_close(void);
/* [pretest] device recovery: reopens of 0 main out, 1 PHONES, 2 filter loop, 3 capture; main-out losses */
long audio_reopens(int which);
long audio_main_lost(void);

/* ---- display (x11.c) ---- */
int display_open(void);
int display_fd(void);
void display_present(canvas_t *c);
int display_poll_touch(int *x, int *y, int *action);   /* 1 if an event was returned; action 1 down, 2 up, 0 move */
void display_close(void);

/* [touch2] the rectangle of the last successful hit test (x, y, w, h): the touch helpers below record it so the
 * app's Shell can light the button and test "lift inside" (UI thread only) */
extern int sp16_hit[4];
static inline int sp16_in(int x, int y, int bx, int by, int bw, int bh)
{
    if (x < bx || x >= bx + bw || y < by || y >= by + bh) return 0;
    sp16_hit[0] = bx; sp16_hit[1] = by; sp16_hit[2] = bw; sp16_hit[3] = bh;
    return 1;
}

#endif
