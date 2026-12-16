/* UTILITY page drawing. Geometry and colours measured from stock 1.60 in the emulator (2026-11-25):
 * list title p0401_listtitle 18,108 764x28 ("UTILITY", white); outline p0404_listoutline 18,143 764x309;
 * rows 28 px from y 143: section = p0403_listsubtitle 750 wide, text at x 34; setting = p0411_genlist (label half,
 * x 18, 375 wide) + right half x 393 375 wide, label text x 54, value text x 429;
 * selected row: label p0411_genlist_2slc (light) + value p0412_setlist_2slc (grey-blue), black text, cursor
 * p0413_setlistcursor at x 32; editing: label p0412_setlist_2slc + value p0411_genlist_2slc, cursor at x 407;
 * text colour cfd3de, black on selected rows; scrollbar p0405_scrollbar at x 773, track 149..446. */
#include <stdio.h>
#include <string.h>
#include "sp16.h"
#include "utility.h"
#include "listwin.h"

int UTIL_TEXT_SIZE = 20, UTIL_TEXT_XSCALE = 90, UTIL_TEXT_BASE = 24;

static const uint32_t TEXT = 0xffcfd3de, TEXT_SEL = 0xff000000, TITLE = 0xffffffff;

static void text(emit_fn emit, void *ectx, const char *s, int x, int y, int w, uint32_t c)
{
    draw_op_t o;
    if (!s || !s[0]) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = s; o.x = x; o.y = y + UTIL_TEXT_BASE; o.w = w; o.h = UTIL_ROW_H; o.clip_y = y;
    o.size = UTIL_TEXT_SIZE; o.xscale = UTIL_TEXT_XSCALE; o.argb = c; o.ellipsis = 1;
    emit(ectx, &o);
}

static void image(emit_fn emit, void *ectx, const char *name, int x, int y)
{
    draw_op_t o;
    image_t *im = skin_picture(name);
    if (!im) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_IMAGE; o.im = im; o.x = x; o.y = y; o.w = im->w; o.h = im->h; o.opacity = 100;
    emit(ectx, &o);
}

/* the HOME page's header and status bar only, with the gear lit and the title "HOME > UTILITY" */
static void decide(void *ctx, const char *path, const part_t *p, choice_t *ch)
{
    utility_model_t *u = ctx;
    const int in_bar = strstr(path, "/ref_1_L_100/") != NULL, in_head = strstr(path, "/ref_1_L_110_1/") != NULL;
    if (!in_bar && !in_head) {
        if (p->kind == P_REF && (!strcmp(p->pic, "100") || !strcmp(p->pic, "110_1"))) return;
        ch->show = 0;                                         /* tiles, master meter, dock */
        return;
    }
    home_decide(u->home, path, p, ch);
    if (in_bar && strstr(p->key, "f_1_p0051_titlejoint")) ch->show = 1;
    if (in_head && strstr(p->key, "utilityicon")) ch->state = "on";
    if (in_head && !strcmp(p->key, "bt_5_p0016_trsptbtn")) ch->state = "2slc";   /* the gear's button, lit */
}

int utility_visible(const utility_model_t *u)
{
    return u->visible > 0 && u->visible < UTIL_VISIBLE ? u->visible : UTIL_VISIBLE;
}

void utility_scroll_to_cursor(utility_model_t *u)
{
    u->top = listwin_follow(u->cursor, u->top, u->n, utility_visible(u));   /* [ui] [uipolish] */
    if (u->cursor == 1 && u->rows[0].header) u->top = 0;      /* keep the first section title in view */
}

int utility_row_at(const utility_model_t *u, int y)
{
    int r;
    if (y < UTIL_Y0 || y >= UTIL_Y0 + utility_visible(u) * UTIL_ROW_H) return -1;
    r = u->top + (y - UTIL_Y0) / UTIL_ROW_H;
    return r < u->n ? r : -1;
}

/* [uipolish] the multi-select check mark (no stock picture): 14 x 12, a 2 px stroke, anti-aliased, white (tinted) */
static float seg_dist(float px, float py, float ax, float ay, float bx, float by)
{
    const float dx = bx - ax, dy = by - ay;
    float t = ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy), ex, ey;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    ex = px - (ax + t * dx); ey = py - (ay + t * dy);
    return ex * ex + ey * ey;
}
static float root(float v)                                    /* plain C99, no libm: a few Newton steps (v < 400) */
{
    float r = v > 1 ? v / 2 : 1;
    int k;
    if (v <= 0) return 0;
    for (k = 0; k < 12; k++) r = 0.5f * (r + v / r);
    return r;
}
static const image_t *check_image(void)
{
    static image_t im;
    static uint32_t px[14 * 12];
    int x, y;
    if (im.px) return &im;
    for (y = 0; y < 12; y++)
        for (x = 0; x < 14; x++) {
            const float cx = x + 0.5f, cy = y + 0.5f;
            float d = seg_dist(cx, cy, 1.5f, 6.5f, 5.0f, 10.0f), d2 = seg_dist(cx, cy, 5.0f, 10.0f, 12.5f, 1.5f), a;
            if (d2 < d) d = d2;
            d = root(d);
            a = 1.6f - d;                                     /* half stroke 1.1 px + 0.5 px edge ramp */
            a = a < 0 ? 0 : a > 1 ? 1 : a;
            px[y * 14 + x] = (uint32_t)(a * 255.0f + 0.5f) << 24 | 0xffffffu;
        }
    im.w = 14; im.h = 12; im.px = px;
    return &im;
}

static void text_right(emit_fn emit, void *ectx, const char *s, int x, int y, int w, uint32_t c)
{
    draw_op_t o;
    if (!s || !s[0]) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = s; o.x = x; o.y = y + UTIL_TEXT_BASE; o.w = w; o.h = UTIL_ROW_H; o.clip_y = y;
    o.size = UTIL_TEXT_SIZE; o.xscale = UTIL_TEXT_XSCALE; o.argb = c; o.align = 2; o.ellipsis = 1;
    emit(ectx, &o);
}

void utility_walk(utility_model_t *u, emit_fn emit, void *ectx)
{
    draw_op_t o;
    int i;
    const int vis = utility_visible(u);
    memset(&o, 0, sizeof o);
    o.kind = OP_FILL; o.w = SCREEN_W; o.h = SCREEN_H; o.argb = 0xff000000u;
    emit(ectx, &o);
    skin_walk("200", 0, 0, decide, u, emit, ectx);
    image(emit, ectx, "p0061_titleutility_on", 74, 10);
    home_walk_header(u->home, emit, ectx);

    skin_sliced("p0401_listtitle", NULL, 18, 108, 764, 28, emit, ectx);
    text(emit, ectx, u->title ? u->title : "UTILITY", 39, 108, 300, TITLE);
    for (i = 0; i < vis && u->top + i < u->n; i++) {
        const util_row_t *r = &u->rows[u->top + i];
        const int y = UTIL_Y0 + i * UTIL_ROW_H, sel = u->top + i == u->cursor && !r->dim;
        if (r->header) {
            skin_sliced("p0403_listsubtitle", NULL, 18, y, 750, UTIL_ROW_H, emit, ectx);
            text(emit, ectx, r->label, 34, y, 350, TEXT);
            text_right(emit, ectx, r->aux, 429, y, 324, UTIL_TEXT_DIM);     /* [uipolish] e.g. free space */
            continue;
        }
        if (sel && u->editing) {
            skin_sliced("p0412_setlist", "2slc", 18, y, 375, UTIL_ROW_H, emit, ectx);
            skin_sliced("p0411_genlist", "2slc", 393, y, 375, UTIL_ROW_H, emit, ectx);
            image(emit, ectx, "p0413_setlistcursor", 407, y + 5);
        } else if (sel) {
            skin_sliced("p0411_genlist", "2slc", 18, y, 375, UTIL_ROW_H, emit, ectx);
            skin_sliced("p0412_setlist", "2slc", 393, y, 375, UTIL_ROW_H, emit, ectx);
            image(emit, ectx, "p0413_setlistcursor", 32, y + 5);
        } else {
            skin_sliced("p0411_genlist", "1nrm", 18, y, 375, UTIL_ROW_H, emit, ectx);
            skin_sliced("p0411_genlist", "1nrm", 393, y, 375, UTIL_ROW_H, emit, ectx);
        }
        {
            const uint32_t c = r->dim ? UTIL_TEXT_DIM : sel ? TEXT_SEL : TEXT;
            text(emit, ectx, r->label, 54, y, r->check ? 309 : 335, c);
            text(emit, ectx, r->value, 429, y, 335, c);
            text_right(emit, ectx, r->aux, 429, y, 324, UTIL_TEXT_DIM);
        }
        if (r->check) {                                       /* [uipolish] multi-selected: check mark, label cell's end */
            const image_t *ck = check_image();
            memset(&o, 0, sizeof o);
            o.kind = OP_IMAGE; o.im = ck; o.x = 369; o.y = y + 8; o.w = ck->w; o.h = ck->h; o.opacity = 100;
            o.tint = sel ? 0xff000000u : TEXT;
            emit(ectx, &o);
        }
    }
    skin_sliced("p0404_listoutline", NULL, 18, 143, 764, vis * UTIL_ROW_H + 1, emit, ectx);
    {                                                         /* scrollbar thumb, track 149..446 ([ui] listwin.h) */
        int y, h;
        if (listwin_thumb(u->n, vis, u->top, vis * UTIL_ROW_H - 11, 0, &y, &h)) skin_sliced("p0405_scrollbar", NULL, 773, 149 + y, 3, h, emit, ectx);
    }
}

/* [uipolish] F6: an app's breadcrumb "HOME > UTILITY > <rest>" over utility_walk's "HOME > UTILITY", drawn as CHOP's
 * (chop.c): the bar's own base over the old crumb, UTILITY off, the joint, the rest as text */
void utility_walk_crumb(const char *rest, emit_fn emit, void *ectx)
{
    const image_t *u = skin_picture("p0061_titleutility_off");
    const int jx = u ? 74 + u->w : 150;
    draw_op_t o;
    statusbar_restore(74, 320, emit, ectx);                   /* up to x 394: KEY (from ~400) is the Shell's */
    image(emit, ectx, "p0061_titleutility_off", 74, 10);
    image(emit, ectx, "p0051_titlejoint", jx, 13);
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = rest; o.x = jx + 13; o.y = 22; o.w = 300; o.h = 18; o.size = 15; o.xscale = 90;
    o.argb = 0xffffffffu;
    emit(ectx, &o);
}

/* ---- [touch2] small SETTING popup (stock AMP ENVELOPE SETTING) ---- */
static void fillr(emit_fn emit, void *ectx, int x, int y, int w, int h, uint32_t argb)
{
    draw_op_t o;
    memset(&o, 0, sizeof o);
    o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = argb;
    emit(ectx, &o);
}

void utility_popup_walk(const char *title, const char *const *labels, const char *const *values, int n, int cursor,
                        int editing, emit_fn emit, void *ectx)
{
    utility_popup_walk_at(title, labels, values, n, cursor, editing, UPOP_Y, 0, n, emit, ectx);
}
/* [tidy2] the same popup at y0 showing rows top..top+vis-1 of n (CH MAPPING SETTING: y0 25, 14 of 16, scrollbar) */
void utility_popup_walk_at(const char *title, const char *const *labels, const char *const *values, int n, int cursor,
                           int editing, int y0, int top, int vis, emit_fn emit, void *ectx)
{
    int i;
    const int ry = y0 + UPOP_ROW_Y - UPOP_Y, h = ry - y0 + vis * UTIL_ROW_H + 4;
    /* [tidy4] stock popups darken the page behind to 20 % (tapcheck: k = 0.200 on all 17 stock popups = black 80 %) */
    fillr(emit, ectx, 0, 0, SCREEN_W, SCREEN_H, y0 != UPOP_Y ? 0x99000000u : 0xcc000000u);
    fillr(emit, ectx, UPOP_X, y0, 580, h, 0xff31495au);                      /* frame + title bar (stock 49,73,90) */
    fillr(emit, ectx, UPOP_X + 2, ry - 1, 576, vis * UTIL_ROW_H + 2, 0xff000000u);
    text(emit, ectx, title, UPOP_X + 21, y0 + 4, 300, TITLE);
    image(emit, ectx, "p0396_closebtn", 656, y0);
    {   /* [ui] listwin.h */
        int ty, th;
        top = listwin_clamp(top, n, vis);
        if (listwin_thumb(n, vis, top, vis * UTIL_ROW_H - 8, 0, &ty, &th)) skin_sliced("p0405_scrollbar", NULL, 680, ry + 3 + ty, 3, th, emit, ectx);
    }
    labels += top; values += top; cursor -= top; n = vis;
    for (i = 0; i < n; i++) {
        const int y = ry + i * UTIL_ROW_H, sel = i == cursor;
        if (sel && editing) {
            skin_sliced("p0412_setlist", "2slc", 113, y, 281, UTIL_ROW_H, emit, ectx);
            skin_sliced("p0411_genlist", "2slc", 394, y, 281, UTIL_ROW_H, emit, ectx);
            image(emit, ectx, "p0413_setlistcursor", 405, y + 5);
        } else if (sel) {
            skin_sliced("p0411_genlist", "2slc", 113, y, 281, UTIL_ROW_H, emit, ectx);
            skin_sliced("p0412_setlist", "2slc", 394, y, 281, UTIL_ROW_H, emit, ectx);
            image(emit, ectx, "p0413_setlistcursor", 124, y + 5);
        } else {
            skin_sliced("p0411_genlist", "1nrm", 113, y, 281, UTIL_ROW_H, emit, ectx);
            skin_sliced("p0412_setlist", "1nrm", 394, y, 281, UTIL_ROW_H, emit, ectx);
        }
        text(emit, ectx, labels[i], 149, y, 240, sel ? TEXT_SEL : TEXT);
        text(emit, ectx, values[i], 430, y, 240, sel ? TEXT_SEL : TEXT);
    }
}

int utility_popup_row_at(int n, int x, int y)
{
    if (x < UPOP_X || x >= UPOP_X + 580 || y < UPOP_Y || y >= UPOP_ROW_Y + n * UTIL_ROW_H + 4) return -2;
    if (x >= 113 && x < 675 && y >= UPOP_ROW_Y && y < UPOP_ROW_Y + n * UTIL_ROW_H) return (y - UPOP_ROW_Y) / UTIL_ROW_H;
    return -1;
}

int utility_popup_close_at(int x, int y) { return sp16_in(x, y, 650, UPOP_Y, 40, 36); }
