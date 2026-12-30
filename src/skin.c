/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* Skin reader and drawer: EMBER16's own asset set only (docs/ASSETS_PLAN.md): <set>/assets.pak or the loose folder
 * (picture/<name>.png, layout/<id>.lay, colors.csv, tokens.csv, font/ember16.ttf; day/ = THEME DAY). [noStock] The
 * unit's own skin (/root/gui/Resource/skin16) and font are never read: Pioneer's firmware keeps them for itself. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "sp16.h"
#include "partmemo.h"

static uint32_t g_colors[256];
static char g_own[256];                                     /* the set in use: <set> or <set>/day */
void (*skin_source_hook)(int kind, const char *name, int src) = NULL;   /* src 0 = ours, 2 = none */

/* ---------- small caches ---------- */
typedef struct { char name[64]; image_t *im; int missing; } pic_entry;
static pic_entry *g_pics; static int g_npics, g_cappics;
typedef struct { char id[16]; layout_t *l; } lay_entry;
static lay_entry g_lays[160]; static int g_nlays;

/* split one line on commas (no quoting in layout files); returns field count */
static int split(char *line, char **f, int max)
{
    int n = 0;
    f[n++] = line;
    for (; *line && n < max; line++)
        if (*line == ',') { *line = 0; f[n++] = line + 1; }
    return n;
}

static void load_op_map(void);                        /* [ownassets] below */
static FILE *own_fopen(const char *rel);              /* [assetspack] below: a file of our set (pack or folder) */

/* ---------- colour list ---------- */
/* [ownassets] our palette: UTF-8 lines "c001,#RRGGBB,opacity" ('#' comments); overrides / fills the table */
static int load_own_colors(void)
{
    char line[256];
    FILE *f;
    int n = 0, i;
    for (i = 0; i < 256; i++) g_colors[i] = 0xffff00ffu;           /* magenta = unknown */
    if (!(f = own_fopen("colors.csv"))) return 0;
    while (fgets(line, sizeof line, f)) {
        char *f2[4];
        unsigned rgb;
        if (line[0] != 'c' || split(line, f2, 4) < 3) continue;
        if (f2[1][0] != '#' || sscanf(f2[1] + 1, "%6x", &rgb) != 1) continue;
        {
            int id = atoi(f2[0] + 1), op = atoi(f2[2]);
            if (id > 0 && id < 256) { g_colors[id] = (uint32_t)(op * 255 / 100) << 24 | (rgb & 0xffffffu); n++; }
        }
    }
    fclose(f);
    return n;
}

uint32_t skin_color(int id) { return id > 0 && id < 256 ? g_colors[id] : 0xffff00ffu; }

static int *g_hash; static unsigned g_hcap;                /* (the picture hash, below) */
static char g_own_base[256];                                /* the set's folder; g_own = it or its day/ set */
static int g_day;

#include "ownpack.inc"                                       /* [assetspack] the set as one file */
static int g_pak_n;                                         /* ownpack_open's result: >0 pack, 0 folder, -1 broken pack */
/* [assetspack] a file of our set by its name relative to the set (the DAY set adds "day/"): from the pack when there
 * is one, else from the folder. */
static FILE *own_fopen(const char *rel)
{
    char path[384];
    if (g_pak) {
        const ownpack_entry *e;
        snprintf(path, sizeof path, "%s%s", g_day ? "day/" : "", rel);
        if (!(e = ownpack_find(path)) || !e->len) return NULL;
        return fmemopen((void *)e->data, e->len, "r");
    }
    snprintf(path, sizeof path, "%s/%s", g_own, rel);
    return fopen(path, "r");
}
static image_t *own_png(const char *name)
{
    char path[384];
    if (g_pak) {
        const ownpack_entry *e;
        snprintf(path, sizeof path, "%spicture/%s.png", g_day ? "day/" : "", name);
        return (e = ownpack_find(path)) ? png_decode(e->data, e->len) : NULL;
    }
    snprintf(path, sizeof path, "%s/picture/%s.png", g_own, name);
    return png_load(path);
}
int skin_own_pack(void) { return g_pak_n; }
/* [assetspack] every picture name of our current set (no ".png"), from the pack or the folder; returns the count */
#include <dirent.h>
int skin_own_pictures(void (*cb)(const char *name, void *ctx), void *ctx)
{
    char path[384], nm[128];
    int n = 0;
    if (g_pak) {
        uint32_t i;
        size_t pl;
        snprintf(path, sizeof path, "%spicture/", g_day ? "day/" : "");
        pl = strlen(path);
        for (i = 0; i < g_npake; i++) {
            const char *s = g_pake[i].name;
            size_t l = strlen(s);
            if (strncmp(s, path, pl) || strchr(s + pl, '/') || l < pl + 5 || strcmp(s + l - 4, ".png") || l - pl - 4 >= sizeof nm) continue;
            memcpy(nm, s + pl, l - pl - 4); nm[l - pl - 4] = 0;
            cb(nm, ctx); n++;
        }
    } else {
        DIR *d;
        struct dirent *e;
        snprintf(path, sizeof path, "%s/picture", g_own);
        if (!(d = opendir(path))) return 0;
        while ((e = readdir(d)) != NULL) {
            size_t l = strlen(e->d_name);
            if (l <= 4 || l - 4 >= sizeof nm || strcmp(e->d_name + l - 4, ".png")) continue;
            memcpy(nm, e->d_name, l - 4); nm[l - 4] = 0;
            cb(nm, ctx); n++;
        }
        closedir(d);
    }
    return n;
}

/* [noStock] our set: dir (NULL / "" = SP16_SKIN_DIR, else SKIN_OWN_DEFAULT_DIR). 0 = its colours loaded; -1 = no set
 * there (nothing would draw: the caller says so loudly). Called once at start; THEME DAY switches with skin_set_day. */
int skin_init(const char *dir)
{
    const char *e = getenv("SP16_SKIN_DIR");
    if (!dir || !*dir) dir = e && *e ? e : SKIN_OWN_DEFAULT_DIR;
    snprintf(g_own_base, sizeof g_own_base, "%s", dir);
    snprintf(g_own, sizeof g_own, "%s%s", g_own_base, g_day ? "/day" : "");
    g_pak_n = ownpack_open(g_own_base);                     /* [assetspack] */
    if (g_pak_n < 0) {                                      /* [emergency] a damaged pack: nothing of it, no loose files */
        snprintf(g_own_base, sizeof g_own_base, "%s/.damaged-pack", dir);   /* (so no folder file is opened either) */
        snprintf(g_own, sizeof g_own, "%s", g_own_base);
        load_own_colors();
        snprintf(g_own_base, sizeof g_own_base, "%s", dir);   /* the font path stays the set's (the log names it) */
        return -2;
    }
    load_own_colors();
    load_op_map();
    return g_colors[1] != 0xffff00ffu ? 0 : -1;
}
const char *skin_pack_why(void) { return g_pak_why; }   /* [emergency] "" or why assets.pak was refused */
const char *skin_dir(void) { return g_own_base; }

/* [ownassets] forget every loaded picture and layout and read the colours again (a set change while running).
 * The old pictures stay allocated: pages and renderers may still hold their pointers for the frame in flight. */
static unsigned g_skin_gen = 1;                                  /* [assetsday] bumped on every set change */
unsigned skin_generation(void) { return g_skin_gen; }
static void (*g_dirty_fn)(void *, const image_t *); static void *g_dirty_ctx;
void skin_set_image_dirty_hook(void (*fn)(void *ctx, const image_t *im), void *ctx) { g_dirty_fn = fn; g_dirty_ctx = ctx; }
void skin_image_dirty(const image_t *im) { if (g_dirty_fn && im) g_dirty_fn(g_dirty_ctx, im); }
static void skin_reload(void)
{
    g_skin_gen++;
    if (g_hash) memset(g_hash, 0, sizeof *g_hash * g_hcap);
    g_npics = 0;
    g_nlays = 0;
    load_own_colors();
    load_op_map();
}

/* [ownassets] THEME DAY: our skin's light set (<own>/day). Returns 1 if it changed. */
int skin_set_day(int on)
{
    on = on ? 1 : 0;
    if (on == g_day) return 0;
    g_day = on;
    snprintf(g_own, sizeof g_own, "%s%s", g_own_base, g_day ? "/day" : "");
    skin_reload();
    return 1;
}
int skin_day(void) { return g_day; }

/* [ownassets] colours the page code draws itself (fills, text) follow the palette in the DAY set: a colour near one of
 * our tokens' night values takes that token's day value; other greys are matched on brightness; strong colours (track
 * colours, the lock red, meters) stay. From <own>/day/tokens.csv; no table = colours unchanged. */
typedef struct { uint32_t from, to; int grey, text, own; } op_pair;   /* own: to is no token's night value */
static op_pair g_pairs[160]; static int g_npairs;
static struct { uint32_t in, out; } g_opc[2][512];
static int chroma(uint32_t c) { int r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255, mx = r > g ? (r > b ? r : b) : (g > b ? g : b), mn = r < g ? (r < b ? r : b) : (g < b ? g : b); return mx - mn; }
static int luma(uint32_t c) { return (int)(0.299f * (c >> 16 & 255) + 0.587f * (c >> 8 & 255) + 0.114f * (c & 255)); }
static void load_op_map(void)
{
    char line[160];
    FILE *f;
    g_npairs = 0;
    memset(g_opc, 0, sizeof g_opc);
    if (!skin_day()) return;
    if (!(f = own_fopen("tokens.csv"))) return;
    while (fgets(line, sizeof line, f) && g_npairs < (int)(sizeof g_pairs / sizeof g_pairs[0])) {
        char *a = strchr(line, ','), *b = a ? strchr(a + 1, ',') : NULL;
        unsigned x, y;
        if (line[0] == '#' || !a || !b || sscanf(a + 1, "#%6x", &x) != 1 || sscanf(b + 1, "#%6x", &y) != 1) continue;
        *a = 0;                                               /* the token name: fixed ones (tinted pictures) skipped */
        if (!strcmp(line, "paper") || !strcmp(line, "ink") || !strcmp(line, "text.ink")) continue;
        g_pairs[g_npairs].from = x; g_pairs[g_npairs].to = y; g_pairs[g_npairs].grey = chroma(x) <= 40;
        g_pairs[g_npairs].text = !strncmp(line, "text.", 5) || !strncmp(line, "icon", 4) || !strcmp(line, "line.max") || !strcmp(line, "focus");
        g_npairs++;
    }
    fclose(f);
    {   /* [day2] a DAY value that is no token's night value is already in the light palette: kept as it is */
        int i, j;
        for (i = 0; i < g_npairs; i++) {
            g_pairs[i].own = 1;
            for (j = 0; j < g_npairs; j++) if (g_pairs[j].from == g_pairs[i].to) { g_pairs[i].own = 0; break; }
        }
    }
}
uint32_t skin_op_color(uint32_t argb, int text)
{
    unsigned h;
    uint32_t c = argb & 0xffffffu, best = c;
    int i, bd = 1 << 30;
    if (!g_npairs) return argb;
    text = text ? 1 : 0;
    h = (c * 2654435761u) >> 23 & 511;
    if (g_opc[text][h].in == (c | 0x01000000u)) return (argb & 0xff000000u) | g_opc[text][h].out;
    for (i = 0; i < g_npairs; i++)                            /* [day2] already a DAY colour (skin_color() reads the DAY */
        if (g_pairs[i].own && g_pairs[i].to == c) {           /* colors.csv): mapping it again snapped light greys to */
            g_opc[text][h].in = c | 0x01000000u; g_opc[text][h].out = c;   /* whatever night token was nearest */
            return argb;
        }
    for (i = 0; i < g_npairs; i++) {                          /* text takes text tokens, fills the others */
        uint32_t p = g_pairs[i].from;
        if (g_pairs[i].text != text) continue;
        int dr = (int)(p >> 16 & 255) - (int)(c >> 16 & 255), dg = (int)(p >> 8 & 255) - (int)(c >> 8 & 255), db = (int)(p & 255) - (int)(c & 255);
        int d = dr * dr + dg * dg + db * db;
        if (d < bd) { bd = d; best = g_pairs[i].to; }
    }
    if (bd > 30 * 30) {                                       /* not a token colour */
        if (chroma(c) > 40) best = c;                         /* strong colour: keep */
        else {                                                /* a grey: the grey token of the nearest brightness */
            int l = luma(c), bl = 1 << 30;
            for (i = 0; i < g_npairs; i++)
                if (g_pairs[i].grey && g_pairs[i].text == text && abs(luma(g_pairs[i].from) - l) < bl) { bl = abs(luma(g_pairs[i].from) - l); best = g_pairs[i].to; }
        }
    }
    g_opc[text][h].in = c | 0x01000000u; g_opc[text][h].out = best;
    return (argb & 0xff000000u) | best;
}
/* [assetsday] text contrast against the ground it is drawn on (WCAG 2 relative luminance / ratio). OWN skins only (the
 * renderer calls it; STOCK never). DAY: any text under 4.5:1 is fixed; the dark OWN set: text on a coloured ground (a
 * badge: track colours, the PLUGIN badge, selected rows) only - its dim grey captions are the stock look, kept.
 * Fix: coloured text keeps its hue and moves in lightness away from the ground until it reads; grey text (or a hue
 * that cannot get there) becomes white or near-black, whichever reads better (a grey only just past 4.5:1 read badly:
 * the SET SCALE root pad's "0" in DAY). */
static double wl_ch(int v) { double x = v / 255.0; return x <= 0.03928 ? x / 12.92 : pow((x + 0.055) / 1.055, 2.4); }
double skin_luminance(uint32_t c) { return 0.2126 * wl_ch(c >> 16 & 255) + 0.7152 * wl_ch(c >> 8 & 255) + 0.0722 * wl_ch(c & 255); }
double skin_contrast(uint32_t a, uint32_t b)
{
    const double la = skin_luminance(a), lb = skin_luminance(b);
    return la > lb ? (la + 0.05) / (lb + 0.05) : (lb + 0.05) / (la + 0.05);
}
static void to_hsl(uint32_t c, float *h, float *s, float *l)
{
    const float r = (c >> 16 & 255) / 255.0f, g = (c >> 8 & 255) / 255.0f, b = (c & 255) / 255.0f;
    const float mx = fmaxf(r, fmaxf(g, b)), mn = fminf(r, fminf(g, b)), d = mx - mn;
    *l = (mx + mn) / 2; *h = 0; *s = 0;
    if (d <= 0) return;
    *s = *l > 0.5f ? d / (2 - mx - mn) : d / (mx + mn);
    *h = mx == r ? (g - b) / d + (g < b ? 6 : 0) : mx == g ? (b - r) / d + 2 : (r - g) / d + 4;
    *h /= 6;
}
static float hue2(float p, float q, float t)
{
    if (t < 0) t += 1;
    if (t > 1) t -= 1;
    return t < 1.0f / 6 ? p + (q - p) * 6 * t : t < 0.5f ? q : t < 2.0f / 3 ? p + (q - p) * (2.0f / 3 - t) * 6 : p;
}
static uint32_t from_hsl(float h, float s, float l)
{
    float r = l, g = l, b = l;
    if (s > 0) {
        const float q = l < 0.5f ? l * (1 + s) : l + s - l * s, p = 2 * l - q;
        r = hue2(p, q, h + 1.0f / 3); g = hue2(p, q, h); b = hue2(p, q, h - 1.0f / 3);
    }
    return (uint32_t)(r * 255 + 0.5f) << 16 | (uint32_t)(g * 255 + 0.5f) << 8 | (uint32_t)(b * 255 + 0.5f);
}
#define TC_WANT 4.6                                         /* 4.5:1 plus a margin for anti-aliased grounds */
uint32_t skin_text_contrast(uint32_t argb, uint32_t ground)
{
    static struct { uint32_t t, g, out; int used; } memo[256];
    const uint32_t t = argb & 0xffffffu, gr = ground & 0xffffffu;
    const unsigned h = ((t * 2654435761u) ^ (gr * 40503u)) >> 24 & 255;
    uint32_t out = t;
    if (!g_day && chroma(gr) <= 40) return argb;           /* dark OWN: badges only */
    if (memo[h].used && memo[h].t == t && memo[h].g == gr) return (argb & 0xff000000u) | memo[h].out;
    if (skin_contrast(t, gr) < TC_WANT) {
        int done = 0;
        if (chroma(t) > 40) {                               /* keep the hue: walk the lightness away from the ground */
            float hh, ss, ll, k;
            const int up = skin_luminance(gr) < 0.18;
            to_hsl(t, &hh, &ss, &ll);
            for (k = ll; k >= 0.0f && k <= 1.0f; k += up ? 0.01f : -0.01f) {
                const uint32_t c = from_hsl(hh, ss, k);
                if (skin_contrast(c, gr) >= TC_WANT) { out = c; done = 1; break; }
            }
        }
        if (!done) {
            const double cw = skin_contrast(0xffffffu, gr), cb = skin_contrast(0x000000u, gr);
            out = cw >= cb ? 0xffffffu : skin_contrast(0x101214u, gr) >= TC_WANT ? 0x101214u : 0x000000u;
        }
    }
    memo[h].t = t; memo[h].g = gr; memo[h].out = out; memo[h].used = 1;
    return (argb & 0xff000000u) | out;
}
/* [assetsmerge] Disabled text must stay dim. The pages grey a disabled button / row / value by drawing its words in
 * one of two near-black greys (popup buttons: stock's 33,34,36; DIM_RGB / home.c's knob dim 59,65,64) or with a low
 * alpha. Matched on the colour as the code wrote it (before the DAY mapping, which turns it into dark ink on light =
 * "enabled"). text.on.light (#1f2428) and the caption grey #5a6973 are NOT in it: those are readable text. */
int skin_text_dim(uint32_t authored)
{
    const uint32_t rgb = authored & 0xffffffu, a = authored >> 24;
    return (a > 0 && a < 0x99) || rgb == 0x212224u || rgb == 0x3b4140u || rgb == (TEXT_DIM_GREY & 0xffffffu) || rgb == (TEXT_DIM_GREY_SEL & 0xffffffu);
}
#define TC_DIM_LO 2.0                                       /* a disabled word: readable as a word, */
#define TC_DIM_AIM 2.4
#define TC_DIM_HI 3.0                                       /* clearly dimmer than any enabled text (>= 4.5) */
uint32_t skin_text_contrast_dim(uint32_t argb, uint32_t ground)
{
    const uint32_t t = argb & 0xffffffu, gr = ground & 0xffffffu;
    double r;
    float hh, ss, ll, k;
    int up;
    if (!g_day && chroma(gr) <= 40) return argb;           /* dark OWN: as stock on plain grounds (the stock look) */
    if (g_day && skin_luminance(gr) > 0.4)                  /* DAY on a light ground: one fixed slate grey, 1.8..3.5:1 on */
        return (argb & 0xff000000u) | 0x7a7e82u;            /* every light DAY ground (surfaces, tabs, selected rows); was */
                                                            /* #878b8f before the dimmer DAY grounds (day2, 2026-12-19) */
    r = skin_contrast(t, gr);
    if (r >= TC_DIM_LO && r <= TC_DIM_HI) return argb;
    up = skin_luminance(gr) < 0.18;                         /* the side enabled text sits on: lighter on dark grounds */
    to_hsl(chroma(t) > 40 ? t : gr, &hh, &ss, &ll);
    if (chroma(t) <= 40) ss = 0;
    to_hsl(gr, &k, &k, &ll);                                /* start at the ground's lightness, walk away from it */
    for (k = ll; k >= 0.0f && k <= 1.0f; k += up ? 0.005f : -0.005f) {
        const uint32_t c = from_hsl(hh, ss, k);
        if (skin_contrast(c, gr) >= TC_DIM_AIM) return (argb & 0xff000000u) | c;
    }
    return argb;
}
uint32_t skin_code_rgb(uint32_t rgb, int text) { return skin_day() ? skin_op_color(0xff000000u | rgb, text) & 0xffffffu : rgb & 0xffffffu; }
const char *skin_own_dir(void) { return g_own; }

/* the font file: Ember16 Sans of our set (one font for both sets) [noStock] never the unit's */
const char *skin_font_path(void)
{
    static char p[320];
    snprintf(p, sizeof p, "%s/font/ember16.ttf", g_own_base);
    return p;
}

/* [ownassets] Mac harness: the name a loaded picture was asked for by (NULL = not a skin picture) */
const char *skin_picture_name(const image_t *im)
{
    /* [optui] by a table (was a walk over every picture: asked for each picture of the dock in each paint while Push reads it) */
    static int *tab; static unsigned cap; static int n; static unsigned gen;
    unsigned i;
    if (!im) return NULL;
    if (gen != g_skin_gen) { gen = g_skin_gen; n = 0; if (tab) memset(tab, 0, sizeof *tab * cap); }
    if ((unsigned)g_npics * 2 > cap) {
        unsigned nc = cap ? cap : 1024;
        int *t;
        while (nc < (unsigned)g_npics * 2) nc *= 2;
        if (!(t = calloc(nc, sizeof *t))) return NULL;
        free(tab); tab = t; cap = nc; n = 0;
    }
#define PN_AT(p) ((((unsigned)((uintptr_t)(p) >> 3) * 2654435761u) >> 7) & (cap - 1))
    for (; n < g_npics; n++) {
        if (!g_pics[n].im) continue;
        for (i = PN_AT(g_pics[n].im); tab[i]; i = (i + 1) & (cap - 1)) {}
        tab[i] = n + 1;
    }
    if (!cap) return NULL;
    for (i = PN_AT(im); tab[i]; i = (i + 1) & (cap - 1)) if (g_pics[tab[i] - 1].im == im) return g_pics[tab[i] - 1].name;
#undef PN_AT
    return NULL;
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
    memset(&g_pics[g_npics], 0, sizeof g_pics[0]);
    snprintf(g_pics[g_npics].name, sizeof g_pics[0].name, "%s", name);
    g_pics[g_npics].im = own_png(name);                       /* [assetspack] pack or folder */
    if (skin_source_hook) skin_source_hook(0, name, g_pics[g_npics].im ? 0 : 2);
    g_pics[g_npics].missing = !g_pics[g_npics].im;
    if (g_pics[g_npics].missing && skin_miss_hook) skin_miss_hook(name);
    if (skin_load_hook) skin_load_hook(0, name, !g_pics[g_npics].missing, g_pics[g_npics].im ? g_pics[g_npics].im->w : 0, g_pics[g_npics].im ? g_pics[g_npics].im->h : 0);
    g_npics++;
    if ((unsigned)g_npics * 2 > g_hcap) { if (hash_grow()) { g_npics--; return NULL; } }   /* (re)hashes every entry */
    else hash_put(g_npics - 1);
    return g_pics[g_npics - 1].im;
}

#if SP16_GPU_GBM
/* ---------- [gpu612] picture pack: every decoded skin picture in one file ----------
 * On Linux 6.12 the skin lives on the eMMC's FAT volume (<data>/stock-gui), where opening each of the ~1900 picture
 * files costs a scan of a 190 KB directory: 4.8 s of kernel time for the names alone on a cold start, 8.3 s with the
 * PNG decoding (stock, UBIFS: ~1 s). The pack holds the decoded pixels of every picture loaded at the last miss, one
 * sequential read. Key: the stock-gui release stamp, the picture folder's mtime and size, and every name in it
 * (readdir: one pass, no lookups) - a firmware update, a synced file or any added / removed picture changes it. A
 * key mismatch or a broken file = not used (the pictures load one by one as before, then the pack is written anew).
 * Layout: "S16PICK1", u64 key, u32 count, count x {char name[64], i32 w, i32 h}, then the pixels in that order. */
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#define PACK_MAGIC "S16PICK1"
static uint64_t pack_key(void)
{
    char path[384], buf[64];
    uint64_t h = 1469598103934665603ull;
    struct stat st;
    DIR *d;
    struct dirent *e;
    FILE *f;
    size_t n;
#define MIX(p, len) do { const unsigned char *q_ = (const unsigned char *)(p); size_t i_; for (i_ = 0; i_ < (len); i_++) { h ^= q_[i_]; h *= 1099511628211ull; } } while (0)
    MIX(g_own, strlen(g_own));                                 /* [noStock] our set only: its folder (dark / DAY) */
    if (g_pak) MIX(g_pak_stamp, sizeof g_pak_stamp);          /* [assetspack] the pack file's mtime + size */
    snprintf(path, sizeof path, "%s/picture", g_own);
    if (!g_pak && stat(path, &st) == 0) { long long v[2] = {(long long)st.st_mtime, (long long)st.st_size}; MIX(v, sizeof v); }
#undef MIX
    return h ? h : 1;
}

int skin_pack_load(const char *file)
{
    FILE *f = fopen(file, "rb");
    char magic[8];
    uint64_t key = 0;
    uint32_t cnt = 0, i;
    struct { char name[64]; int32_t w, h; } *hd = NULL;
    uint8_t *px = NULL;
    size_t total = 0, off = 0;
    image_t *ims = NULL;
    if (!f) return -1;
    if (fread(magic, 1, 8, f) != 8 || memcmp(magic, PACK_MAGIC, 8) || fread(&key, 8, 1, f) != 1 || fread(&cnt, 4, 1, f) != 1
        || cnt == 0 || cnt > 20000 || key != pack_key()) { fclose(f); return -1; }
    hd = malloc(sizeof *hd * cnt);
    if (!hd || fread(hd, sizeof *hd, cnt, f) != cnt) goto bad;
    for (i = 0; i < cnt; i++) {
        if (hd[i].w <= 0 || hd[i].h <= 0 || hd[i].w > 4096 || hd[i].h > 4096) goto bad;
        hd[i].name[63] = 0;
        total += (size_t)hd[i].w * hd[i].h * 4;
    }
    px = malloc(total ? total : 1);
    ims = calloc(cnt, sizeof *ims);
    if (!px || !ims || fread(px, 1, total, f) != total) goto bad;
    fclose(f);
    /* the pictures stay for the life of the program (as png_load's): one block for the pixels, one for the heads */
    for (i = 0; i < cnt; i++) {
        image_t *im = &ims[i];
        im->w = hd[i].w; im->h = hd[i].h; im->px = (uint32_t *)(px + off);
        off += (size_t)im->w * im->h * 4;
        if (g_npics == g_cappics) {
            pic_entry *t = realloc(g_pics, sizeof *t * (g_cappics ? g_cappics * 2 : 256));
            if (!t) break;
            g_pics = t; g_cappics = g_cappics ? g_cappics * 2 : 256;
        }
        memset(&g_pics[g_npics], 0, sizeof g_pics[0]);
        snprintf(g_pics[g_npics].name, sizeof g_pics[0].name, "%s", hd[i].name);
        g_pics[g_npics].im = im;
        g_npics++;
        if ((unsigned)g_npics * 2 > g_hcap) { if (hash_grow()) { g_npics--; break; } }
        else hash_put(g_npics - 1);
    }
    free(hd);
    return (int)i;
bad:
    fclose(f); free(hd); free(px); free(ims);
    return -1;
}

int skin_pack_save(const char *file)
{
    char tmp[400];
    FILE *f;
    uint64_t key = pack_key();
    uint32_t cnt = 0;
    int i, ok;
    struct { char name[64]; int32_t w, h; } hd;
    if (!key) return -1;
    for (i = 0; i < g_npics; i++) if (!g_pics[i].missing && g_pics[i].im) cnt++;
    if (!cnt) return -1;
    snprintf(tmp, sizeof tmp, "%s.tmp", file);
    if (!(f = fopen(tmp, "wb"))) return -1;
    ok = fwrite(PACK_MAGIC, 1, 8, f) == 8 && fwrite(&key, 8, 1, f) == 1 && fwrite(&cnt, 4, 1, f) == 1;
    for (i = 0; ok && i < g_npics; i++) {
        if (g_pics[i].missing || !g_pics[i].im) continue;
        memset(&hd, 0, sizeof hd);
        snprintf(hd.name, sizeof hd.name, "%s", g_pics[i].name);
        hd.w = g_pics[i].im->w; hd.h = g_pics[i].im->h;
        ok = fwrite(&hd, sizeof hd, 1, f) == 1;
    }
    for (i = 0; ok && i < g_npics; i++) {
        const image_t *im = g_pics[i].im;
        if (g_pics[i].missing || !im) continue;
        ok = fwrite(im->px, 4, (size_t)im->w * im->h, f) == (size_t)im->w * im->h;
    }
    if (fflush(f) != 0) ok = 0;
    if (ok) fsync(fileno(f));
    if (fclose(f) != 0) ok = 0;
    if (!ok || rename(tmp, file) != 0) { unlink(tmp); return -1; }
    return (int)cnt;
}
#endif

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

/* [ownassets] our layout file <own>/layout/<id>.lay (docs/ASSETS_PLAN.md): one part per line,
 * "<part key> <x> <y> <w> <h> [opacity]" separated by spaces, '#' comments, a leading '*' marks a text part; parts
 * in drawing order (the first is drawn first, at the bottom).
 * Turned into the stock reader's line form (U+25A0 / U+25CF lead, comma fields) so one parser serves both. */
static char *own_layout(const char *id)
{
    char path[320], line[256], *out = NULL;
    size_t n = 0, cap = 0;
    FILE *f;
    int src = 2;
    snprintf(path, sizeof path, "layout/%s.lay", id);
    if ((f = own_fopen(path))) {                              /* [assetspack] pack or folder */
        src = 0;
        while (fgets(line, sizeof line, f)) {
            char key[128], buf[256];
            int x, y, w, h, op = 100, k, text = 0, m;
            const char *p = line;
            while (*p == ' ' || *p == '\t') p++;
            if (*p == '#' || *p == '\n' || *p == '\r' || !*p) continue;
            if (*p == '*') { text = 1; p++; }
            k = sscanf(p, "%127s %d %d %d %d %d", key, &x, &y, &w, &h, &op);
            if (k < 5) continue;
            m = snprintf(buf, sizeof buf, "%s%s,%d,%d,%d,%d,%d\n", text ? "\xe2\x97\x8f" : "\xe2\x96\xa0", key, op, x, y, w, h);
            if (m <= 0 || m >= (int)sizeof buf) continue;
            /* our files list parts in drawing order (first = bottom); the stock list is top first: prepend */
            if (n + (size_t)m + 1 > cap) { char *t2 = realloc(out, cap = (n + (size_t)m + 1) * 2); if (!t2) break; out = t2; }
            memmove(out + m, out, n); memcpy(out, buf, (size_t)m); n += (size_t)m; out[n] = 0;
        }
        fclose(f);
        if (!out) out = calloc(1, 1);
    }
    if (skin_source_hook) skin_source_hook(1, id, src);
    return out;
}

layout_t *skin_layout(const char *id)
{
    char *t, *line, *next;
    layout_t *l;
    int i, cap = 64;
    for (i = 0; i < g_nlays; i++)
        if (!strcmp(g_lays[i].id, id)) return g_lays[i].l;
    t = own_layout(id);                                       /* [ownassets] */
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

/* [optui] The pictures of one (base, state): all slice pieces by name, looked up once per skin set. Walkers may pass a base
 * from a buffer they rewrite (digit and number pictures), so an entry is found by its text, never by the pointer; the caller
 * keeps the entry it used last (`last`), and one compare confirms it. A miss is told to skin_miss_hook each time (uisweep). */
enum { SL_TL, SL_L, SL_T, SL_TC, SL_TR, SL_CL, SL_CC, SL_CR, SL_BL, SL_BC, SL_BR, SL_C, SL_R, SL_B, SL_ONE, SL_OFF, SL_N };
static const char *const SL_NAME[SL_N] = { "tl", "l", "t", "tc", "tr", "cl", "cc", "cr", "bl", "bc", "br", "c", "r", "b", NULL, "off" };
typedef struct { char base[72], state[20]; unsigned gen; uint32_t have; int hasstate; image_t *im[SL_N]; } slices_t;
static slices_t **g_sl; static unsigned g_slcap, g_nsl;       /* open addressing, at most half full */
static unsigned sl_hash(const char *b, const char *st)
{
    unsigned h = 2166136261u;
    while (*b) { h ^= (unsigned char)*b++; h *= 16777619u; }
    h ^= '/'; h *= 16777619u;
    if (st) while (*st) { h ^= (unsigned char)*st++; h *= 16777619u; }
    return h ^ h >> 15;
}
static int sl_is(const slices_t *s, const char *base, const char *state)
{
    return s->hasstate == (state != NULL) && !strcmp(s->base, base) && (!state || !strcmp(s->state, state));
}
static slices_t *slices(const char *base, const char *state, slices_t **last)
{
    slices_t *s = last ? *last : NULL;
    unsigned i;
    if (!s || !sl_is(s, base, state)) {
        if (strlen(base) >= sizeof s->base || (state && strlen(state) >= sizeof s->state)) return NULL;
        if ((g_nsl + 1) * 2 > g_slcap) {
            const unsigned nc = g_slcap ? g_slcap * 2 : 512;
            slices_t **t = calloc(nc, sizeof *t);
            unsigned k;
            if (!t) return NULL;
            for (k = 0; k < g_slcap; k++) if (g_sl[k]) {
                for (i = sl_hash(g_sl[k]->base, g_sl[k]->hasstate ? g_sl[k]->state : NULL) & (nc - 1); t[i]; i = (i + 1) & (nc - 1)) {}
                t[i] = g_sl[k];
            }
            free(g_sl); g_sl = t; g_slcap = nc;
        }
        for (i = sl_hash(base, state) & (g_slcap - 1); (s = g_sl[i]) && !sl_is(s, base, state); i = (i + 1) & (g_slcap - 1)) {}
        if (!s) {
            if (!(s = calloc(1, sizeof *s))) return NULL;
            strcpy(s->base, base);
            if (state) { s->hasstate = 1; strcpy(s->state, state); }
            g_sl[i] = s; g_nsl++;
        }
        if (last) *last = s;
    }
    if (s->gen != g_skin_gen) { s->gen = g_skin_gen; s->have = 0; }
    return s;
}
/* a piece that may not exist: a miss is not kept in the picture table (the slices_t keeps it) */
static image_t *pic2_try(const char *base, const char *state, const char *suffix)
{
    char name[96], path[128];
    if (g_pak) {
        if (state && suffix) snprintf(name, sizeof name, "%s_%s_%s", base, state, suffix);
        else if (state || suffix) snprintf(name, sizeof name, "%s_%s", base, state ? state : suffix);
        else snprintf(name, sizeof name, "%s", base);
        snprintf(path, sizeof path, "%spicture/%s.png", g_day ? "day/" : "", name);
        if (!ownpack_find(path)) { if (skin_source_hook) skin_source_hook(0, name, 2); if (skin_miss_hook) skin_miss_hook(name); return NULL; }
        return skin_picture(name);
    }
    return pic2(base, state, suffix);
}
static image_t *slice(slices_t *s, const char *base, const char *state, int k)
{
    if (!s) return pic2(base, k == SL_OFF ? "off" : state, k == SL_OFF ? NULL : SL_NAME[k]);
    if (!(s->have >> k & 1u) || (!s->im[k] && skin_miss_hook)) {
        s->im[k] = pic2_try(base, k == SL_OFF ? "off" : state, k == SL_OFF ? NULL : SL_NAME[k]);
        s->have |= 1u << k;
    }
    return s->im[k];
}

/* 9-slice (tl..br), 3-slice horizontal (l, c, r) or vertical (t, c, b), or a single picture tiled */
static void walk_sliced(const sink_t *k, const char *base, const char *state, int x, int y, int w, int h, int op, uint32_t tint, slices_t **last)
{
    slices_t *S = slices(base, state, last);
#define SL(n) slice(S, base, state, n)
    image_t *tl = SL(SL_TL), *l = SL(SL_L), *t = SL(SL_T);
    if (tl) {
        image_t *tc = SL(SL_TC), *tr = SL(SL_TR), *cl = SL(SL_CL), *cc = SL(SL_CC), *cr = SL(SL_CR), *bl = SL(SL_BL),
                *bc = SL(SL_BC), *br = SL(SL_BR);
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
        image_t *m = SL(SL_C), *r = SL(SL_R);
        int rw = r ? r->w : 0;
        op_image(k, l, x, y, l->w, h, op, tint);
        op_image(k, m, x + l->w, y, w - l->w - rw, h, op, tint);
        op_image(k, r, x + w - rw, y, rw, h, op, tint);
    } else if (t) {
        image_t *m = SL(SL_C), *b = SL(SL_B);
        int bh = b ? b->h : 0;
        op_image(k, t, x, y, w, t->h, op, tint);
        op_image(k, m, x, y + t->h, w, h - t->h - bh, op, tint);
        op_image(k, b, x, y + h - bh, w, bh, op, tint);
    } else {
        image_t *one = SL(SL_ONE);
        op_image(k, one, x, y, w, h, op, tint);
    }
#undef SL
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
    static unsigned gen[2];                             /* [assetsday] the set's colours; rebuilt on a live set change */
    image_t *m = &im[on ? 1 : 0];
    if (!m->px || gen[on ? 1 : 0] != g_skin_gen) {
        const uint32_t rgb = skin_code_rgb(on ? 0xffffffu : 0xd2d6d9u, 1);
        const int had = m->px != NULL;
        gen[on ? 1 : 0] = g_skin_gen;
        const int W = 50, H = 32, x0 = 14, y0 = 5, sz = 22;
        int x, y;
        m->w = W; m->h = H;
        if (had) memset(m->px, 0, (size_t)W * H * sizeof(uint32_t));
        else m->px = calloc((size_t)W * H, sizeof(uint32_t));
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
        if (had) skin_image_dirty(m);
    }
    return m;
}

/* [optui] A page's parts as the walk meets them, made on its first walk and kept: each node is its own copy of the part with
 * its path (what decide() is given), the answers of decide()'s name questions (partmemo.h) and the pictures it used last. One
 * tree per (layout, decide function), as the question numbers are per page file. */
typedef struct wtree wtree_t;
typedef struct { part_t p; const char *path; wtree_t *kids; const char *sub; slices_t *sl; int hslot, hbtn; struct part_memo memo; } wnode_t;
struct wtree { char id[24]; decide_fn fn; layout_t *l; int hdr, n; wnode_t *nd; wtree_t *next; };
static wtree_t *g_trees; static unsigned g_tree_gen;
static void tree_free(wtree_t *t)
{
    while (t) {
        wtree_t *nx = t->next;
        int i;
        for (i = 0; i < t->n; i++) { tree_free(t->nd[i].kids); free((void *)t->nd[i].path); }
        free(t->nd); free(t);
        t = nx;
    }
}
static wtree_t *tree_new(const char *path, const char *id, decide_fn fn)
{
    wtree_t *t = calloc(1, sizeof *t);
    int i;
    if (!t) return NULL;
    snprintf(t->id, sizeof t->id, "%s", id);
    t->fn = fn; t->hdr = !strcmp(id, "110_1");
    t->l = skin_layout(id);
    if (!t->l || t->l->n <= 0) return t;
    if (!(t->nd = calloc((size_t)t->l->n, sizeof *t->nd))) return t;
    t->n = t->l->n;
    for (i = 0; i < t->n; i++) {
        wnode_t *d = &t->nd[i];
        const size_t len = strlen(path) + 1 + strlen(t->l->parts[i].key) + 1;
        char *s = malloc(len);
        d->p = t->l->parts[i];
        d->p.memo = &d->memo;
        if (s) snprintf(s, len, "%s/%s", path, d->p.key);
        d->path = s;
        d->hslot = t->hdr ? hdr_slot(d->p.key, &d->hbtn) : -1;
    }
    return t;
}
static wtree_t *tree_in(wtree_t **list, const char *path, const char *id, decide_fn fn)
{
    wtree_t *t;
    for (t = *list; t; t = t->next) if (t->fn == fn && !strcmp(t->id, id)) return t;
    if ((t = tree_new(path, id, fn))) { t->next = *list; *list = t; }
    return t;
}

static void walk_rec(const sink_t *k, wtree_t *T, int ox, int oy, decide_fn fn, void *ctx, int depth)
{
    const int hdr = skin_header_xy && T->hdr;
    int hdr_shown = 0, hdr_x = 0, hdr_y = 0;
    int i;
    if (!T->l || depth > 8) return;
    for (i = T->n - 1; i >= 0; i--) {                             /* the list is front to back: draw back first */
        wnode_t *d = &T->nd[i];
        const part_t *p = &d->p;
        choice_t ch;
        int x = ox + p->x, y = oy + p->y, op;
        if (!d->path) continue;                                   /* no memory when it was made */
        memset(&ch, 0, sizeof ch);
        ch.show = 1;
        if (fn) fn(ctx, d->path, p, &ch);
        if (!ch.show) continue;
        y += ch.dy;                                               /* [sys] */
        x += ch.dx;                                               /* [uipolish] */
        op = ch.opacity ? ch.opacity : p->opacity;
        int pw = p->w + ch.dw;                                    /* [bpmkey] */
        if (hdr && d->hslot >= 0) {                               /* [modmatrix] five header buttons */
            const int slot = d->hslot, btn = d->hbtn;
            x = ox + 486 + slot * 56 + ch.dx + (btn ? 0 : 1);
            if (btn) pw = 52;
            if (btn && slot == 4) { hdr_shown = 1; hdr_x = ox + 486 + 3 * 56; hdr_y = y; }
        }
        switch (p->kind) {
        case P_REF: {
            char lid[24];
            const char *id = ch.layout;
            wtree_t *t;
            if (!id && d->kids && d->sub) id = d->sub;            /* the part's own layout, found before */
            else if (!id) {
                if (skin_layout(p->pic)) snprintf(lid, sizeof lid, "%s", p->pic);
                else snprintf(lid, sizeof lid, "%s_1", p->pic);
                id = lid;
            }
            if (!(t = tree_in(&d->kids, d->path, id, fn))) break;
            if (id == lid) d->sub = t->id;
            walk_rec(k, t, x, y, fn, ctx, depth + 1);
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
                        x, y, pw, p->h + ch.dh, op, ch.tint, &d->sl);
            break;
        case P_F: case P_B: case P_O: {
            const char *base = ch.pic ? ch.pic : p->pic;
            slices_t *S = slices(base, ch.state, &d->sl);
            image_t *im = slice(S, base, ch.state, SL_ONE);
            if (!im && !ch.state) im = slice(S, base, NULL, SL_OFF);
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
        walk_sliced(k, "p0016_trsptbtn", skin_header_xy_lit ? "2slc" : "1nrm", hdr_x, hdr_y, 52, 50, 100, 0, NULL);
        if (ic) op_image(k, ic, hdr_x + 1, hdr_y + 9, ic->w, ic->h, 100, 0);
    }
}

void skin_sliced(const char *base, const char *state, int x, int y, int w, int h, emit_fn emit, void *ectx)
{
    sink_t k;
    k.emit = emit; k.ectx = ectx;
    walk_sliced(&k, base, state, x, y, w, h, 100, 0, NULL);
}

void skin_walk(const char *layout_id, int x, int y, decide_fn fn, void *ctx, emit_fn emit, void *ectx)
{
    char path[32];
    wtree_t *t;
    sink_t k;
    k.emit = emit; k.ectx = ectx;
    if (g_tree_gen != g_skin_gen) { tree_free(g_trees); g_trees = NULL; g_tree_gen = g_skin_gen; }   /* another set: read again */
    snprintf(path, sizeof path, "L_%s", layout_id);
    if ((t = tree_in(&g_trees, path, layout_id, fn))) walk_rec(&k, t, x, y, fn, ctx, 0);
}

/* [optui] What the first drawing of each page would do, a little at a time while nothing else happens: read every layout of the set,
 * then look up the slice pictures of their parts in the usual states (most lookups are of pieces that do not exist, each a
 * search of the pack: the first picture of a page took 10-30 ms longer than the next). One call = one layout, or some
 * parts' lookups. Returns 0 when all is done (again from the start after a set change). */
int skin_warm(void)
{
    static const char *const ST[] = { NULL, "1nrm", "2slc", "3fcs", "on", "off" };
    static unsigned gen; static char (*ids)[16]; static int n, i, part;
    int k, work = 0;
    if (gen != g_skin_gen) {
        gen = g_skin_gen; free(ids); ids = NULL; n = i = part = 0;
        if (g_pak) {
            char pre[16];
            uint32_t e;
            size_t pl;
            snprintf(pre, sizeof pre, "%slayout/", g_day ? "day/" : "");
            pl = strlen(pre);
            for (e = 0; e < g_npake; e++) {
                const char *s = g_pake[e].name;
                const size_t l = strlen(s);
                char (*t)[16];
                if (strncmp(s, pre, pl) || l < pl + 5 || l - pl - 4 >= sizeof *ids || strcmp(s + l - 4, ".lay")) continue;
                if (!(t = realloc(ids, sizeof *ids * (size_t)(n + 1)))) break;
                ids = t;
                memcpy(ids[n], s + pl, l - pl - 4); ids[n][l - pl - 4] = 0; n++;
            }
        }
        return n > 0;
    }
    if (i >= 2 * n) return 0;
    if (i < n) { (void)skin_layout(ids[i++]); return 1; }     /* first round: the layouts */
    {
        const layout_t *l = skin_layout(ids[i - n]);          /* second round: their parts' pictures */
        for (; l && part < l->n && work < 24; part++) {
            const part_t *p = &l->parts[part];
            const int sliced = p->kind == P_FT || p->kind == P_BT || p->kind == P_OT;
            if (!sliced && p->kind != P_F && p->kind != P_B && p->kind != P_O) continue;
            if (!p->pic[0]) continue;
            for (k = 0; k < (int)(sizeof ST / sizeof *ST); k++) {
                slices_t *s = slices(p->pic, ST[k], NULL);
                int q;
                if (!s || s->have) continue;                  /* drawn already, or another part had the same picture */
                if (sliced) {
                    for (q = SL_TL; q <= SL_T; q++) (void)slice(s, p->pic, ST[k], q);
                    if (s->im[SL_TL]) for (q = SL_TC; q <= SL_BR; q++) (void)slice(s, p->pic, ST[k], q);
                    else if (s->im[SL_L] || s->im[SL_T]) for (q = SL_C; q <= SL_B; q++) (void)slice(s, p->pic, ST[k], q);
                    else (void)slice(s, p->pic, ST[k], SL_ONE);
                } else (void)slice(s, p->pic, ST[k], SL_ONE);
                work += 4;
            }
        }
        if (!l || part >= l->n) { i++; part = 0; }
    }
    return i < 2 * n;
}

/* [theme] the theme engine lives with the skin (every build that draws links skin.c) */
#include "theme.c"

/* [fxicons3] the effect icons, too */
#include "fxicons.c"

#include "emergency.inc"                                     /* [emergency] the no-assets screen */
