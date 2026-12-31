/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [library] the LIBRARY's drawing (library.h). Part of browse.c, so every build that has the browser has it. */
#include <math.h>
#include "library.h"
#include "trackmenu.h"
#include "miditrack.h"
#define LB_X 18
#define LB_W 660
#define LB_CAP 0xff5a6973u
#define LB_TXT 0xffbdbec6u
#define LB_ON 0xffced3deu
const char *const LIB_GROUP_NAME[LIB_GROUPS] = {"ALL", "KICK", "SNARE", "CLAP", "HAT", "PERC", "DRUM LOOP", "BASS", "CHORD", "MELODY", "VOCAL", "FX", "UNSORTED"};
static const char *const LB_TAB[LIB_TABS] = {"SOUNDS", "FAVORITES", "RECENT", "SEARCH", "FOLDERS"};
static const char *const LB_BTN[LIBB_N] = {"PREVIEW", "STAR", "SET GROUP", "ASSIGNED", "UNLOAD", "SETTING"};
static void lb_fill(emit_fn emit, void *ectx, int x, int y, int w, int h, uint32_t c)
{
    draw_op_t o;
    memset(&o, 0, sizeof o); o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = c;
    emit(ectx, &o);
}
static void lb_code(emit_fn emit, void *ectx, int x, int y, int w, int h, uint32_t rgb) { lb_fill(emit, ectx, x, y, w, h, 0xff000000u | skin_code_rgb(rgb, 0)); }
static void lb_text(emit_fn emit, void *ectx, const char *s, int x, int base, int w, int size, int align, uint32_t c)
{
    draw_op_t o;
    if (!s || !s[0]) return;
    memset(&o, 0, sizeof o); o.kind = OP_TEXT; o.text = s; o.x = x; o.y = base; o.w = w; o.h = size + 4; o.clip_y = base - size;
    o.size = size; o.xscale = 100; o.align = align; o.argb = c; o.ellipsis = 1;
    emit(ectx, &o);
}
static void lb_frame(emit_fn emit, void *ectx, int x, int y, int w, int h, uint32_t c, int t)
{
    lb_fill(emit, ectx, x, y, w, t, c); lb_fill(emit, ectx, x, y + h - t, w, t, c); lb_fill(emit, ectx, x, y + t, t, h - 2 * t, c); lb_fill(emit, ectx, x + w - t, y + t, t, h - 2 * t, c);
}
static void lb_button(emit_fn emit, void *ectx, int x, int y, int w, int h, const char *s, int size, int lamp)   /* lamp: -1 none, 0 off, 1 lit */
{
    skin_sliced("p5101_fxgenbtn", "1nrm", x, y, w, h, emit, ectx);
    if (lamp >= 0) skin_sliced("p0021_indicator", lamp ? "on" : "off", x + 7, y + 3, w - 14, 4, emit, ectx);
    lb_text(emit, ectx, s, x + 2, y + h / 2 + (lamp >= 0 ? 6 : 4), w - 4, size, 1, lamp == 1 ? LB_ON : LB_TXT);
}
static const image_t *lb_star(int on)                             /* 17 px, drawn once: filled / outline */
{
    static uint32_t px[2][17 * 17];
    static image_t im[2];
    const int k = on ? 1 : 0;
    int x, y, i, j, a;
    if (im[k].px) return &im[k];
    for (y = 0; y < 17; y++) for (x = 0; x < 17; x++) {
        int n = 0;
        for (j = 0; j < 4; j++) for (i = 0; i < 4; i++) {
            const float dx = x + (i + 0.5f) / 4.0f - 8.5f, dy = y + (j + 0.5f) / 4.0f - 9.0f, r = sqrtf(dx * dx + dy * dy);
            float t = atan2f(dx, -dy) / 1.2566371f, e;
            t = fabsf(t - floorf(t + 0.5f)) * 1.2566371f;                       /* angle from the nearest point of the star */
            e = 8.3f * 3.5f * sinf(0.62831853f) / (3.5f * sinf(0.62831853f - t) + 8.3f * sinf(t));     /* the edge there */
            if (r <= e && (on || r >= e - 1.35f)) n++;
        }
        a = n * 255 / 16; px[k][y * 17 + x] = n ? (uint32_t)a << 24 | 0xffffffu : 0;
    }
    im[k].w = im[k].h = 17; im[k].px = px[k];
    return &im[k];
}
static void lb_image(emit_fn emit, void *ectx, const image_t *im, int x, int y, uint32_t tint)
{
    draw_op_t o;
    if (!im) return;
    memset(&o, 0, sizeof o); o.kind = OP_IMAGE; o.im = im; o.x = x; o.y = y; o.w = im->w; o.h = im->h; o.opacity = 100; o.tint = tint;
    emit(ectx, &o);
}
static void lb_decide(void *ctx, const char *path, const part_t *p, choice_t *ch)      /* 401's header only */
{
    library_model_t *m = ctx;
    const char *k = p->key;
    if (strstr(path, "/ref_1_L_100/")) {
        home_decide(m->home, path, p, ch);
        if (strstr(k, "_title") && !strstr(k, "titlebase") && !strstr(k, "titlehome")) ch->show = 0;
        if (strstr(k, "f_1_p0051_titlejoint")) ch->show = 1;
        return;
    }
    if (strstr(path, "/ref_1_L_110_1/")) {
        home_decide(m->home, path, p, ch);
        if (p->x >= 486 || strstr(k, "p0202_projecticon") || !strcmp(k, "bt_1_p0001_genbtn")) ch->show = 0;
        return;
    }
    if (strstr(path, "/ref_1_L_113/") && (strstr(k, "padno") || strstr(k, "padindicator") || strstr(k, "trackframe") || p->kind == P_TEXT)) { ch->show = 0; return; }
    if (p->kind == P_REF || strstr(path, "/ref_1_L_113/")) return;
    ch->show = 0;
}
int library_visible(const library_model_t *m) { return m->kbd ? LIB_ROWS_KBD : LIB_ROWS; }
static void lb_corner(library_model_t *m, emit_fn emit, void *ectx)
{
    const uint32_t c = m->track_color | 0xff000000u, k = 0xff000000u;
    const char *name = m->home && m->home->track[m->track & 15].name[0] ? m->home->track[m->track & 15].name : "EMPTY";
    char t[32], n[4];
    snprintf(n, sizeof n, "%d", m->track + 1);
    snprintf(t, sizeof t, m->loaded ? "LOADED ON PAD %d" : "LOADS ON PAD %d", m->track + 1);
    lb_fill(emit, ectx, 504, 36, 278, 50, m->loaded ? c : k); lb_frame(emit, ectx, 504, 36, 278, 50, c, 2);
    lb_fill(emit, ectx, 512, 43, 38, 36, m->loaded ? k : c);
    lb_text(emit, ectx, n, 512, 69, 38, 22, 1, m->loaded ? c : k);
    lb_text(emit, ectx, t, 560, 54, 214, 11, 0, m->loaded ? k : LB_CAP);
    lb_text(emit, ectx, name, 560, 75, 214, 18, 0, m->loaded ? k : LB_ON);
}
void library_walk(library_model_t *m, emit_fn emit, void *ectx)
{
    const int vis = library_visible(m);
    const uint32_t tc = m->track_color | 0xff000000u;
    int i, j;
    lb_fill(emit, ectx, 0, 0, SCREEN_W, SCREEN_H, 0xff000000u);
    skin_walk("401", 0, 0, lb_decide, m, emit, ectx);
    title_walk("p0062_titletrackmenu", "p0063_titlebrowse", emit, ectx);
    crumb_tail("p0062_titletrackmenu", 74, "LIBRARY", emit, ectx);
    home_walk_header(m->home, emit, ectx);
    lb_corner(m, emit, ectx);
    for (i = 0; i < LIB_TABS; i++) lb_button(emit, ectx, LB_X + i * 133, 96, 130, 30, LB_TAB[i], 13, i == m->tab);
    for (i = 0; i < (m->kbd ? LIBB_UNLOAD : LIBB_N); i++) lb_button(emit, ectx, 686, 96 + i * 48, 96, 45, LB_BTN[i], 13, i == LIBB_PREVIEW ? m->preview : i == LIBB_STAR ? m->star : i == LIBB_GROUP ? m->teach : -1);
    if (m->tab == LIB_SOUNDS) {
        for (i = 0; i < LIB_GROUPS; i++) {
            const int x = LB_X + i * 508 / 10, w = LB_X + (i + 1) * 508 / 10 - x - 3, on = i == m->group;
            const uint32_t c = on ? 0xff000000u : LB_TXT;
            if (on) lb_fill(emit, ectx, x, 132, w, 32, tc); else skin_sliced("p5101_fxgenbtn", "1nrm", x, 132, w, 32, emit, ectx);
            if (i == 6) { lb_text(emit, ectx, "DRUM", x, 147, w, 11, 1, c); lb_text(emit, ectx, "LOOP", x, 159, w, 11, 1, c); }
            else lb_text(emit, ectx, i == 12 ? "UNSORT" : LIB_GROUP_NAME[i], x, 152, w, 11, 1, c);
        }
    } else if (m->tab == LIB_SEARCH) {
        char t[64];
        int w = 0;
        lb_code(emit, ectx, LB_X, 132, LB_W, 32, 0x0b0d0fu); lb_frame(emit, ectx, LB_X, 132, LB_W, 32, 0xff465059u, 1);
        image(emit, ectx, "p0407_searchicon", 28, 138);
        if (m->field && m->field->text[0]) lb_text(emit, ectx, m->field->text, 54, 154, 470, 18, 0, 0xffffffffu);
        else lb_text(emit, ectx, "TYPE A WORD OR TWO", 54, 153, 300, 13, 0, LB_CAP);
        if (m->kbd && m->field->measure) { snprintf(t, sizeof t, "%.*s", m->field->caret, m->field->text); w = m->field->measure(t, 18, 100); image(emit, ectx, "p0355_textcaret", 54 + w + 1, 138); }
        if (m->field && m->field->text[0]) lb_button(emit, ectx, 536, 134, 66, 28, "CLEAR", 12, -1);
        lb_button(emit, ectx, 606, 134, 70, 28, m->kbd ? "DONE" : "KEYS", 12, -1);
    } else {
        lb_code(emit, ectx, LB_X, 132, LB_W, 32, 0x0b0d0fu); lb_frame(emit, ectx, LB_X, 132, LB_W, 32, 0xff293642u, 1);
        if (m->up) lb_button(emit, ectx, LB_X + 2, 134, 60, 28, "UP", 13, -1);
        lb_text(emit, ectx, m->bar, m->up ? 92 : 30, 153, m->up ? 560 : 630, 14, 0, LB_TXT);
    }
    lb_code(emit, ectx, LB_X, LIB_Y0 - 1, LB_W, vis * LIB_ROW_H + 2, 0x050607u);
    for (i = 0; i < vis; i++) {
        const int r = m->top + i, y = LIB_Y0 + i * LIB_ROW_H, on = r == m->cursor && r < m->n;
        const lib_row_t *w = &m->rows[i];
        const uint32_t c = on ? 0xffffffffu : w->assigned ? 0xff427da5u : 0xffcfd3deu;
        int right = 660;
        if (on) lb_fill(emit, ectx, LB_X + 1, y, LB_W - 2, LIB_ROW_H, 0xff2e5476u); else if (r & 1) lb_code(emit, ectx, LB_X + 1, y, LB_W - 2, LIB_ROW_H, 0x0f1214u);
        if (r >= m->n) continue;
        lb_image(emit, ectx, lb_star(w->star), 28, y + 7, w->star ? 0xffe8a230u : on ? 0xff9fb6c9u : 0xff4a555fu);
        if (w->folder) image(emit, ectx, on ? "p3041_folderclose_3fcs" : "p3041_folderclose_1nrm", 54, y + 7);
        lb_text(emit, ectx, w->where, 580, y + 21, 80, 11, 2, on ? 0xffbccbd8u : LB_CAP);
        if (w->key[0]) lb_text(emit, ectx, w->key, 578, y + 21, 40, 15, 1, w->key_fits ? 0xff2cc970u : on ? 0xffffffffu : LB_TXT);
        if (w->bpm[0]) lb_text(emit, ectx, w->bpm, 530, y + 21, 40, 15, 2, w->bpm_fits ? 0xff2cc970u : on ? 0xffffffffu : LB_TXT);
        right = w->bpm[0] ? 532 : w->key[0] ? 576 : w->folder ? 590 : 624;
        if (on && m->wave_on) {
            const int x0 = 370;
            for (j = 0; j < LIB_WAVE; j++) { const int h = 1 + m->wave[j] * 11 / 255; lb_fill(emit, ectx, x0 + j * 3, y + 15 - h, 2, 2 * h, 0xffd6e4f0u); }
            right = x0 - 6;
        }
        lb_text(emit, ectx, w->name, w->folder ? 82 : 54, y + 22, right - (w->folder ? 82 : 54), 17, 0, c);
    }
    if (m->n == 0) lb_text(emit, ectx, m->empty, LB_X, LIB_Y0 + (vis * LIB_ROW_H) / 2, LB_W, 15, 1, LB_CAP);
    lb_frame(emit, ectx, LB_X, LIB_Y0 - 1, LB_W, vis * LIB_ROW_H + 2, 0xff293642u, 1);
    { int y, h; if (listwin_thumb(m->n, vis, m->top, vis * LIB_ROW_H - 4, 14, &y, &h)) lb_fill(emit, ectx, LB_X + LB_W - 5, LIB_Y0 + 2 + y, 3, h, 0xff63717eu); }
    if (m->kbd) { kbd_walk(m->kbd, 0, 312, emit, ectx); return; }
    trackmenu_walk_dock(m->knob, NULL, emit, ectx);
    midi_walk_dock_tab("LIBRARY", emit, ectx);
    {
        static const char *const L[6] = {"GROUP", "KIND", "BPM", "KEY", "WHERE", "PACK"};
        for (i = 0; i < 6; i++) dock_text_label(emit, ectx, L[i], i, 0, m->knob[i].dim);
    }
    lb_text(emit, ectx, m->count, 582, 402, 200, 11, 2, LB_CAP);
    if (m->n > 0 && !m->teach && !m->kbd && (m->tab != LIB_FOLDERS || m->up))   /* how to get at the file actions (user 2026-12-30: DELETE was not found); not on the two drives */
        lb_text(emit, ectx, "SHIFT + PUSH: RENAME, DELETE, INFO", 170, 402, 460, 11, 1, LB_CAP);
    if (m->teach) {
        lb_code(emit, ectx, 120, 176, 470, 200, 0x14181cu); lb_frame(emit, ectx, 120, 176, 470, 200, 0xff63717eu, 1);
        lb_text(emit, ectx, m->teach_folder ? "EVERYTHING IN THIS FOLDER IS" : "THIS SOUND IS", 120, 196, 470, 12, 1, LB_CAP);
        lb_text(emit, ectx, m->teach_name, 134, 219, 442, 18, 1, 0xffffffffu);
        for (i = 1; i < LIB_GROUPS; i++) {
            const int x = 134 + ((i - 1) % 4) * 111, y = 234 + ((i - 1) / 4) * 45, on = i == m->teach_group;
            if (on) lb_fill(emit, ectx, x, y, 108, 41, tc); else skin_sliced("p5101_fxgenbtn", "1nrm", x, y, 108, 41, emit, ectx);
            lb_text(emit, ectx, i == 12 && m->teach_group != 12 ? "AS ITS NAME" : LIB_GROUP_NAME[i], x, y + 26, 108, 13, 1, on ? 0xff000000u : LB_TXT);
        }
    }
}
int library_tab_at(int x, int y) { int i; for (i = 0; i < LIB_TABS; i++) if (sp16_in(x, y, LB_X + i * 133, 92, 131, 38)) return i; return -1; }
int library_group_at(const library_model_t *m, int x, int y)
{
    int i;
    if (m->tab != LIB_SOUNDS) return -1;
    for (i = 0; i < LIB_GROUPS; i++) { const int a = LB_X + i * 508 / 10; if (sp16_in(x, y, a, 130, LB_X + (i + 1) * 508 / 10 - a, 37)) return i; }
    return -1;
}
int library_row_at(const library_model_t *m, int x, int y)
{
    int r;
    if (x < LB_X || x >= LB_X + LB_W || y < LIB_Y0 || y >= LIB_Y0 + library_visible(m) * LIB_ROW_H) return -1;
    r = m->top + (y - LIB_Y0) / LIB_ROW_H;
    return r < m->n ? r : -1;
}
int library_star_at(const library_model_t *m, int x, int y)
{
    const int r = library_row_at(m, x, y);
    return r >= 0 && sp16_in(x, y, LB_X, LIB_Y0 + (r - m->top) * LIB_ROW_H, 34, LIB_ROW_H) ? r : -1;
}
int library_button_at(const library_model_t *m, int x, int y) { int i; for (i = 0; i < (m->kbd ? LIBB_UNLOAD : LIBB_N); i++) if (sp16_in(x, y, 686, 95 + i * 48, 96, 48)) return i; return -1; }
int library_teach_at(int x, int y)
{
    int i;
    for (i = 1; i < LIB_GROUPS; i++) if (sp16_in(x, y, 134 + ((i - 1) % 4) * 111, 234 + ((i - 1) / 4) * 45, 108, 41)) return i;
    return x >= 120 && x < 590 && y >= 176 && y < 376 ? 0 : -1;
}
int library_field_at(const library_model_t *m, int x, int y)
{
    if (m->tab != LIB_SEARCH) return -1;
    if (sp16_in(x, y, 606, 130, 72, 36)) return 2;
    if (m->field && m->field->text[0] && sp16_in(x, y, 536, 130, 68, 36)) return 3;
    return sp16_in(x, y, LB_X, 130, 516, 36) ? 1 : -1;
}
int library_up_at(const library_model_t *m, int x, int y) { return m->up && sp16_in(x, y, LB_X, 130, 66, 38); }
int library_knob_at(int x, int y) { static const int cx[6] = {11, 150, 288, 426, 564, 702}; int k; if (y < 404) return -1; for (k = 0; k < 6; k++) if (sp16_in(x, y, cx[k] - 20, 404, 127, 76)) return k; return -1; }
