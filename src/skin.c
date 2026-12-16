/* skin16 reader and drawer. Reads Pioneer's layout CSVs (UTF-16LE), colour list and pictures from the unit's own
 * /root/gui/Resource/skin16 at run time; nothing of the skin is part of this program. Our own code. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "sp16.h"

static char g_dir[256];
static uint32_t g_colors[256];

/* ---------- small caches ---------- */
typedef struct { char name[64]; image_t *im; int missing; } pic_entry;
static pic_entry *g_pics; static int g_npics, g_cappics;
typedef struct { char id[16]; layout_t *l; } lay_entry;
static lay_entry g_lays[160]; static int g_nlays;

/* ---------- UTF-16LE file -> UTF-8 text ---------- */
static char *read_utf16(const char *path)
{
    FILE *f = fopen(path, "rb");
    long n, i;
    unsigned char *d;
    char *out, *o;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    d = malloc((size_t)n + 2);
    if (!d || fread(d, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(d); return NULL; }
    fclose(f);
    out = o = malloc((size_t)n * 2 + 4);
    if (!out) { free(d); return NULL; }
    i = (n >= 2 && d[0] == 0xff && d[1] == 0xfe) ? 2 : 0;
    for (; i + 1 < n; i += 2) {
        unsigned u = d[i] | d[i + 1] << 8;
        if (u >= 0xd800 && u < 0xe000) { *o++ = '?'; continue; }     /* no surrogates in the skin */
        if (u < 0x80) *o++ = (char)u;
        else if (u < 0x800) { *o++ = (char)(0xc0 | u >> 6); *o++ = (char)(0x80 | (u & 0x3f)); }
        else { *o++ = (char)(0xe0 | u >> 12); *o++ = (char)(0x80 | (u >> 6 & 0x3f)); *o++ = (char)(0x80 | (u & 0x3f)); }
    }
    *o = 0;
    free(d);
    return out;
}

/* split one line on commas (no quoting in layout files); returns field count */
static int split(char *line, char **f, int max)
{
    int n = 0;
    f[n++] = line;
    for (; *line && n < max; line++)
        if (*line == ',') { *line = 0; f[n++] = line + 1; }
    return n;
}

/* ---------- colour list ---------- */
static void load_colors(void)
{
    char path[320], *t, *line, *next;
    int i;
    for (i = 0; i < 256; i++) g_colors[i] = 0xffff00ffu;           /* magenta = unknown */
    snprintf(path, sizeof path, "%s/LS_ColorList.csv", g_dir);
    t = read_utf16(path);
    if (!t) return;
    for (line = t; line && *line; line = next) {
        char *f[16];
        int n;
        char *q;
        int quotes = 0;
        next = line;                                              /* [trackmenu] a quoted name may span lines (c034, c041) */
        for (;;) {
            next = strchr(next, '\n');
            for (q = line, quotes = 0; *q && q != next; q++) if (*q == '"') quotes++;
            if (!next || !(quotes & 1)) break;
            *next = ' ';
        }
        if (next) *next++ = 0;
        n = split(line, f, 16);
        if (n >= 11 && f[1][0] == 'c' && f[1][1] >= '0' && f[1][1] <= '9') {
            int id = atoi(f[1] + 1), r = atoi(f[7]), g = atoi(f[8]), b = atoi(f[9]), op = atoi(f[10]);
            if (id > 0 && id < 256 && f[7][0])
                g_colors[id] = (uint32_t)(op * 255 / 100) << 24 | (uint32_t)(r & 255) << 16 | (g & 255) << 8 | (b & 255);
        }
    }
    free(t);
}

uint32_t skin_color(int id) { return id > 0 && id < 256 ? g_colors[id] : 0xffff00ffu; }

int skin_init(const char *dir)
{
    snprintf(g_dir, sizeof g_dir, "%s", dir);
    load_colors();
    return g_colors[1] != 0xffff00ffu ? 0 : -1;
}

/* ---------- pictures ---------- */
/* [unitfix] name -> entry index through an open-addressing hash (was a linear strcmp over every entry: with the GPU
 * atlas preloading all ~2200 skin pictures, each lookup scanned ~1100 names - the bulk of HOME's 36-38 ms draw-op build
 * on the unit, ~550 picture lookups + their misses per frame; Mac walk 1.48 -> see tools/walkcost_test). */
static int *g_hash; static unsigned g_hcap;               /* entry index + 1, 0 = empty; power of two, <= 50 % full */
static unsigned name_hash(const char *s) { unsigned h = 2166136261u; while (*s) { h ^= (unsigned char)*s++; h *= 16777619u; } return h; }
static void hash_put(int idx)
{
    unsigned m = g_hcap - 1, i = name_hash(g_pics[idx].name) & m;
    while (g_hash[i]) i = (i + 1) & m;
    g_hash[i] = idx + 1;
}
static int hash_grow(void)
{
    unsigned cap = g_hcap ? g_hcap * 2 : 1024;
    int *h = calloc(cap, sizeof *h), i;
    if (!h) return -1;
    free(g_hash); g_hash = h; g_hcap = cap;
    for (i = 0; i < g_npics; i++) hash_put(i);
    return 0;
}
void (*skin_miss_hook)(const char *name) = NULL;   /* [uisweep] Mac harness: a picture asked for but not in the skin */
/* [ownskin] Mac harness: every picture / layout on its first load (kind 0 picture, 1 layout; ok; picture w x h, layout parts) */
void (*skin_load_hook)(int kind, const char *name, int ok, int w, int h) = NULL;
image_t *skin_picture(const char *name)
{
    char path[384];
    if (g_hcap) {
        unsigned m = g_hcap - 1, i = name_hash(name) & m;
        for (; g_hash[i]; i = (i + 1) & m) {
            const pic_entry *e = &g_pics[g_hash[i] - 1];
            if (!strcmp(e->name, name)) { if (e->missing && skin_miss_hook) skin_miss_hook(name); return e->missing ? NULL : e->im; }
        }
    }
    if (g_npics == g_cappics) {
        pic_entry *t = realloc(g_pics, sizeof *t * (g_cappics ? g_cappics * 2 : 256));
        if (!t) return NULL;
        g_pics = t; g_cappics = g_cappics ? g_cappics * 2 : 256;
    }
    snprintf(path, sizeof path, "%s/picture/%s.png", g_dir, name);
    memset(&g_pics[g_npics], 0, sizeof g_pics[0]);
    snprintf(g_pics[g_npics].name, sizeof g_pics[0].name, "%s", name);
    g_pics[g_npics].im = png_load(path);
    g_pics[g_npics].missing = !g_pics[g_npics].im;
    if (g_pics[g_npics].missing && skin_miss_hook) skin_miss_hook(name);
    if (skin_load_hook) skin_load_hook(0, name, !g_pics[g_npics].missing, g_pics[g_npics].im ? g_pics[g_npics].im->w : 0, g_pics[g_npics].im ? g_pics[g_npics].im->h : 0);
    g_npics++;
    if ((unsigned)g_npics * 2 > g_hcap) { if (hash_grow()) { g_npics--; return NULL; } }   /* (re)hashes every entry */
    else hash_put(g_npics - 1);
    return g_pics[g_npics - 1].im;
}

/* ---------- layouts ---------- */
static const char SQUARE[] = "\xe2\x96\xa0", CIRCLE[] = "\xe2\x97\x8f";   /* U+25A0, U+25CF */

static void parse_part(part_t *p, const char *name)
{
    const char *u = strchr(name, '_'), *r;
    char kind[8];
    size_t k = u ? (size_t)(u - name) : strlen(name);
    memset(p, 0, sizeof *p);
    snprintf(p->key, sizeof p->key, "%s", name);
    if (!u || k >= sizeof kind) return;
    memcpy(kind, name, k); kind[k] = 0;
    p->index = atoi(u + 1);
    r = strchr(u + 1, '_');                                       /* rest after "<kind>_<n>_" */
    r = r ? r + 1 : "";
    if (!strcmp(kind, "ref")) {
        p->kind = P_REF;
        if (!strncmp(r, "L_", 2)) snprintf(p->pic, sizeof p->pic, "%s", r + 2);
    } else if (!strcmp(kind, "ds") || !strcmp(kind, "df")) {
        p->kind = kind[1] == 's' ? P_DS : P_DF;
        if (r[0] == 'c') p->color = atoi(r + 1);
        { const char *t = strstr(r, "_t"); if (t) p->thick = atoi(t + 2); }
        if (p->thick <= 0) p->thick = 1;
    } else if (!strcmp(kind, "da")) {
        p->kind = P_DA;
    } else {
        size_t m;
        const char *cm;
        p->kind = !strcmp(kind, "ft") ? P_FT : !strcmp(kind, "bt") ? P_BT : !strcmp(kind, "ot") ? P_OT :
                  !strcmp(kind, "f") ? P_F : !strcmp(kind, "b") ? P_B : !strcmp(kind, "o") ? P_O : P_NONE;
        cm = strstr(r, "_(");                                     /* "_(comment)" is not part of the picture name */
        m = cm ? (size_t)(cm - r) : strlen(r);
        if (m >= sizeof p->pic) m = sizeof p->pic - 1;
        memcpy(p->pic, r, m); p->pic[m] = 0;
    }
}

layout_t *skin_layout(const char *id)
{
    char path[320], *t, *line, *next;
    layout_t *l;
    int i, cap = 64;
    for (i = 0; i < g_nlays; i++)
        if (!strcmp(g_lays[i].id, id)) return g_lays[i].l;
    snprintf(path, sizeof path, "%s/layout/LS_L_%s.csv", g_dir, id);
    t = read_utf16(path);
    if (!t) { if (skin_load_hook) skin_load_hook(1, id, 0, 0, 0); return NULL; }
    l = calloc(1, sizeof *l);
    snprintf(l->id, sizeof l->id, "%s", id);
    l->parts = malloc(sizeof *l->parts * cap);
    for (line = t; line && *line; line = next) {
        char *f[8], *cr;
        int n, text;
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        if ((cr = strchr(line, '\r'))) *cr = 0;
        text = !strncmp(line, CIRCLE, 3);
        if (strncmp(line, SQUARE, 3) && !text) continue;
        n = split(line + 3, f, 8);
        if (n < 6 || !f[2][0]) continue;                          /* section headers have no geometry */
        if (l->n == cap) { cap *= 2; l->parts = realloc(l->parts, sizeof *l->parts * cap); }
        parse_part(&l->parts[l->n], f[0]);
        if (text) l->parts[l->n].kind = P_TEXT;
        l->parts[l->n].opacity = f[1][0] ? atoi(f[1]) : 100;
        l->parts[l->n].x = atoi(f[2]); l->parts[l->n].y = atoi(f[3]);
        l->parts[l->n].w = atoi(f[4]); l->parts[l->n].h = atoi(f[5]);
        l->n++;
    }
    free(t);
    if (g_nlays < (int)(sizeof g_lays / sizeof g_lays[0])) {
        snprintf(g_lays[g_nlays].id, sizeof g_lays[0].id, "%s", id);
        g_lays[g_nlays++].l = l;
    }
    if (skin_load_hook) skin_load_hook(1, id, 1, l->n, 0);           /* [ownskin] */
    return l;
}

int sp16_hit[4];                                             /* [touch2] sp16.h */

/* ---------- drawing ---------- */
static image_t *pic2(const char *base, const char *state, const char *suffix)
{
    char name[96];
    if (state && suffix) snprintf(name, sizeof name, "%s_%s_%s", base, state, suffix);
    else if (state) snprintf(name, sizeof name, "%s_%s", base, state);
    else if (suffix) snprintf(name, sizeof name, "%s_%s", base, suffix);
    else snprintf(name, sizeof name, "%s", base);
    return skin_picture(name);
}

/* ---- the walker emits draw operations; a back end (C canvas or JUCE Graphics) carries them out ---- */
typedef struct { emit_fn emit; void *ectx; } sink_t;

static void op_fill(const sink_t *k, int x, int y, int w, int h, uint32_t argb)
{
    draw_op_t o;
    if (w <= 0 || h <= 0) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = argb;
    k->emit(k->ectx, &o);
}

static void op_image(const sink_t *k, const image_t *im, int x, int y, int w, int h, int opacity, uint32_t tint)
{
    draw_op_t o;
    if (!im || w <= 0 || h <= 0) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_IMAGE; o.im = im; o.x = x; o.y = y; o.w = w; o.h = h; o.opacity = opacity; o.tint = tint;
    k->emit(k->ectx, &o);                                     /* w x h larger than the picture = tiled */
}

/* 9-slice (tl..br), 3-slice horizontal (l, c, r) or vertical (t, c, b), or a single picture tiled */
static void walk_sliced(const sink_t *k, const char *base, const char *state, int x, int y, int w, int h, int op, uint32_t tint)
{
    image_t *tl = pic2(base, state, "tl"), *l = pic2(base, state, "l"), *t = pic2(base, state, "t");
    if (tl) {
        image_t *tc = pic2(base, state, "tc"), *tr = pic2(base, state, "tr"), *cl = pic2(base, state, "cl"),
                *cc = pic2(base, state, "cc"), *cr = pic2(base, state, "cr"), *bl = pic2(base, state, "bl"),
                *bc = pic2(base, state, "bc"), *br = pic2(base, state, "br");
        int lw = tl->w, rw = tr ? tr->w : 0, th = tl->h, bh = bl ? bl->h : 0;
        op_image(k, tl, x, y, tl->w, tl->h, op, tint);
        op_image(k, tc, x + lw, y, w - lw - rw, th, op, tint);
        if (tr) op_image(k, tr, x + w - rw, y, tr->w, tr->h, op, tint);
        op_image(k, cl, x, y + th, lw, h - th - bh, op, tint);
        op_image(k, cc, x + lw, y + th, w - lw - rw, h - th - bh, op, tint);
        op_image(k, cr, x + w - rw, y + th, rw, h - th - bh, op, tint);
        if (bl) op_image(k, bl, x, y + h - bh, bl->w, bl->h, op, tint);
        op_image(k, bc, x + lw, y + h - bh, w - lw - rw, bh, op, tint);
        if (br) op_image(k, br, x + w - rw, y + h - bh, br->w, br->h, op, tint);
    } else if (l) {
        image_t *m = pic2(base, state, "c"), *r = pic2(base, state, "r");
        int rw = r ? r->w : 0;
        op_image(k, l, x, y, l->w, h, op, tint);
        op_image(k, m, x + l->w, y, w - l->w - rw, h, op, tint);
        op_image(k, r, x + w - rw, y, rw, h, op, tint);
    } else if (t) {
        image_t *m = pic2(base, state, "c"), *b = pic2(base, state, "b");
        int bh = b ? b->h : 0;
        op_image(k, t, x, y, w, t->h, op, tint);
        op_image(k, m, x, y + t->h, w, h - t->h - bh, op, tint);
        op_image(k, b, x, y + h - bh, w, bh, op, tint);
    } else {
        image_t *one = pic2(base, state, NULL);
        op_image(k, one, x, y, w, h, op, tint);
    }
}

/* [modmatrix] HOME header with the XY icon (skin.h): the header layout 110_1 holds four icon buttons (bt_2..bt_5_p0016_
 * trsptbtn, 65 wide at 486 / 557 / 628 / 699, icons o_1_p0271..0274 50x32 at the button + 7..9). With skin_header_xy on,
 * they become five buttons 52 wide every 56 px from 486 (TRACK SETTING, MIXER, ARRANGER, XY, UTILITY), the icons centred
 * (button + 1), and the XY button + icon are drawn after the walk, in the same states as the others. */
int skin_header_xy = 0, skin_header_xy_lit = 0;
static int hdr_slot(const char *key, int *btn)          /* -> new slot 0..4 (3 = XY is ours), -1 = not a header icon part */
{
    static const char *bt[4] = { "bt_2_p0016_trsptbtn", "bt_3_p0016_trsptbtn", "bt_4_p0016_trsptbtn", "bt_5_p0016_trsptbtn" };
    static const char *ic[4] = { "o_1_p0271_tracksettingicon", "o_1_p0272_mixericon", "o_1_p0273_songicon", "o_1_p0274_utilityicon" };
    int i;
    for (i = 0; i < 4; i++) {
        if (!strcmp(key, bt[i])) { *btn = 1; return i == 3 ? 4 : i; }
        if (!strcmp(key, ic[i])) { *btn = 0; return i == 3 ? 4 : i; }
    }
    return -1;
}
static const image_t *hdr_xy_icon(int on)               /* the XY pad icon: a square, faint crosshair, the finger dot */
{
    static image_t im[2];
    image_t *m = &im[on ? 1 : 0];
    if (!m->px) {
        const uint32_t rgb = on ? 0xffffffu : 0xd2d6d9u;
        const int W = 50, H = 32, x0 = 14, y0 = 5, sz = 22;
        int x, y;
        m->w = W; m->h = H;
        m->px = calloc((size_t)W * H, sizeof(uint32_t));
        if (!m->px) return NULL;
        for (y = 0; y < H; y++) for (x = 0; x < W; x++) {
            float a = 0;
            const int in = x >= x0 && x < x0 + sz && y >= y0 && y < y0 + sz;
            if (in && (x < x0 + 2 || x >= x0 + sz - 2 || y < y0 + 2 || y >= y0 + sz - 2)) a = 1;       /* the frame */
            else if (in && (x == x0 + sz / 2 || y == y0 + sz / 2) && ((x + y) & 2)) a = 0.45f;          /* dashed crosshair */
            {
                const float dx = x + 0.5f - (x0 + 15.5f), dy = y + 0.5f - (y0 + 7.0f), d = 3.6f + 0.5f - sqrtf(dx * dx + dy * dy);
                if (d > 0) a = a > (d > 1 ? 1 : d) ? a : (d > 1 ? 1 : d);                                    /* the dot */
            }
            if (a > 0) m->px[y * W + x] = ((uint32_t)(a * 255.0f + 0.5f) << 24) | rgb;
        }
    }
    return m;
}

static void walk_rec(const sink_t *k, const char *path, const char *id, int ox, int oy, decide_fn fn, void *ctx, int depth)
{
    const int hdr = skin_header_xy && !strcmp(id, "110_1");
    int hdr_shown = 0, hdr_x = 0, hdr_y = 0;
    layout_t *l = skin_layout(id);
    int i;
    if (!l || depth > 8) return;
    for (i = l->n - 1; i >= 0; i--) {                             /* the list is front to back: draw back first */
        const part_t *p = &l->parts[i];
        char sub[256];
        choice_t ch;
        int x = ox + p->x, y = oy + p->y, op;
        memset(&ch, 0, sizeof ch);
        ch.show = 1;
        snprintf(sub, sizeof sub, "%s/%s", path, p->key);
        if (fn) fn(ctx, sub, p, &ch);
        if (!ch.show) continue;
        y += ch.dy;                                               /* [sys] */
        x += ch.dx;                                               /* [uipolish] */
        op = ch.opacity ? ch.opacity : p->opacity;
        int pw = p->w + ch.dw;                                    /* [bpmkey] */
        if (hdr) {                                                /* [modmatrix] five header buttons */
            int btn = 0;
            const int slot = hdr_slot(p->key, &btn);
            if (slot >= 0) {
                x = ox + 486 + slot * 56 + ch.dx + (btn ? 0 : 1);
                if (btn) pw = 52;
                if (btn && slot == 4) { hdr_shown = 1; hdr_x = ox + 486 + 3 * 56; hdr_y = y; }
            }
        }
        switch (p->kind) {
        case P_REF: {
            char lid[24];
            if (ch.layout) snprintf(lid, sizeof lid, "%s", ch.layout);
            else if (skin_layout(p->pic)) snprintf(lid, sizeof lid, "%s", p->pic);
            else snprintf(lid, sizeof lid, "%s_1", p->pic);
            walk_rec(k, sub, lid, x, y, fn, ctx, depth + 1);
            break;
        }
        case P_DS: op_fill(k, x, y, p->w, p->h, skin_color(p->color)); break;
        case P_DF: {
            uint32_t c = skin_color(p->color);
            int t = p->thick;
            op_fill(k, x, y, p->w, t, c); op_fill(k, x, y + p->h - t, p->w, t, c);
            op_fill(k, x, y + t, t, p->h - 2 * t, c); op_fill(k, x + p->w - t, y + t, t, p->h - 2 * t, c);
            break;
        }
        case P_FT: case P_BT: case P_OT:
            walk_sliced(k, ch.pic ? ch.pic : p->pic, ch.state ? ch.state : (p->kind == P_BT ? "1nrm" : NULL),
                        x, y, pw, p->h + ch.dh, op, ch.tint);
            break;
        case P_F: case P_B: case P_O: {
            image_t *im = pic2(ch.pic ? ch.pic : p->pic, ch.state, NULL);
            if (!im && !ch.state) im = pic2(ch.pic ? ch.pic : p->pic, "off", NULL);
            if (im) op_image(k, im, x, y, im->w, im->h, op, ch.tint);   /* fixed pictures keep their own size */
            break;
        }
        case P_TEXT:
            if (ch.text && ch.text[0]) {
                draw_op_t o;
                memset(&o, 0, sizeof o);
                o.kind = OP_TEXT; o.text = ch.text; o.x = x + ch.text_inset; o.y = y + ch.text_base; o.w = p->w - ch.text_trim; o.h = p->h; o.ellipsis = 1;   /* stock fits the full box width; [mixermotion] trim */
                o.align = ch.text_align; o.size = ch.text_size; o.xscale = ch.text_xscale ? ch.text_xscale : 100;
                o.argb = ch.text_color; o.clip_y = y;
                k->emit(k->ectx, &o);
            }
            break;
        default: break;                                           /* P_DA: drawn by the page */
        }
    }
    if (hdr && hdr_shown) {                                       /* [modmatrix] the XY button (where UTILITY's button shows) */
        const image_t *ic = hdr_xy_icon(skin_header_xy_lit);
        walk_sliced(k, "p0016_trsptbtn", skin_header_xy_lit ? "2slc" : "1nrm", hdr_x, hdr_y, 52, 50, 100, 0);
        if (ic) op_image(k, ic, hdr_x + 1, hdr_y + 9, ic->w, ic->h, 100, 0);
    }
}

void skin_sliced(const char *base, const char *state, int x, int y, int w, int h, emit_fn emit, void *ectx)
{
    sink_t k;
    k.emit = emit; k.ectx = ectx;
    walk_sliced(&k, base, state, x, y, w, h, 100, 0);
}

void skin_walk(const char *layout_id, int x, int y, decide_fn fn, void *ctx, emit_fn emit, void *ectx)
{
    char path[32];
    sink_t k;
    k.emit = emit; k.ectx = ectx;
    snprintf(path, sizeof path, "L_%s", layout_id);
    walk_rec(&k, path, layout_id, x, y, fn, ctx, 0);
}

/* [theme] the theme engine lives with the skin (every build that draws links skin.c) */
#include "theme.c"
