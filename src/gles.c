/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [gpu] GL ES 2 back end for draw_op_t (see gles.h for the design and the pixel rules). Our own code. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif
#include "gles.h"
#include "theme.h"
#if SP16_GPU_GBM
#include <time.h>
#include <unistd.h>
static double prof_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
#endif

#define FLOATS_PER_VERT 20
#define VERTS_PER_QUAD 4
#define MAX_QUADS_PER_DRAW 16000            /* 16-bit indices: 64000 vertices */
#define MAX_RECTS 16                        /* [plaits-screen] was 8: GpuView hands over up to 16 */
#define HIST 4                              /* damage boxes kept for EGL_EXT_buffer_age */

/* [plaits-screen] what one frame changed, for the window copy: its box, or its rectangles when they are much smaller
 * than their box (an engine screen's few moving tiles): the copied area is memory bandwidth the audio cores share */
#define BOXES 12
typedef struct { rect_t r[BOXES]; int n; } boxes_t;

enum { M_FILL = 0, M_PIC = 1, M_XF = 2 };

/* ---------------------------------------------------------------- atlas (builder side) */
typedef struct { int y, h, x; } shelf_t;
/* [optui] page sizes. Before gles_seal: `page` x `page` (the start-up atlas). gles_seal ends that: its pages are cut to what
 * they hold plus a strip for glyphs, and what comes later gets small textures: a changing picture (a waveform, an effect icon,
 * an engine's screen) its own, sent whole; small still ones share LATE_PAGE pages. Why: Mesa etnaviv has no direct way into a
 * tiled texture; glTexSubImage2D makes a temporary of the whole texture's size. For a 2048 x 2048 page that was 16 MB, given
 * back to the kernel after 2 s without use, so the next glyph or icon cost 160 ms (allocate + clear) and the frame after it
 * another 110 ms (free): the hangs on opening pages and popups (unit log 2026-12-22, 40 of them). */
typedef struct { int w, h; } dim_t;
typedef struct { shelf_t *sh; int nsh, capsh, ybot; long used; int w, h, own, closed; } page_t;
#define LATE_PAGE 512
#define OWN_MIN (64 * 64)                   /* a new picture of this size or more: a texture of its own at once */
#define OWN_MAX 160                         /* textures of their own at most (then shared pages) */
/* [optui] the glyph strip in the first page: bands as high as a class of glyphs, filled left to right, with a copy of the
 * coverage here, so all new glyphs of a frame go up in one rectangle per band */
#define GS_H 288
#define GS_BANDS 24
#define STILL_H 64                          /* rows left open for small pictures that do not change (effect icons): in the page = no extra draw */
#define KEEP_H 4                            /* a row of blank texels under it: gles_gl_draw's keep-warm upload */
static const int GS_CLASS[] = {12, 16, 22, 34, 58};
typedef struct { int cls, y, x, d0, d1; } gband_t;   /* y in the strip; d0..d1 = columns new in this frame (d0 < 0: none) */
typedef struct { const void *key; int page, x, y, w, h, dirty, cw, ch; rect_t part; } slot_t;  /* dirty 2: only `part` changed ([plaits-wide]) */   /* [bugfix] cw, ch = the atlas area it owns */

typedef struct { int page, x, y, w, h; size_t off; } upload_t;
typedef struct { int page, first, n; float x0, y0, x1, y1; int mesh, vfirst, no; } batch_t;    /* + the box of its quads. [fxpic] mesh: first / n = its indices, vfirst = its first vertex */


struct gles_frame {
    float *v; int nq, capq;
    batch_t *b; int nb, capb;
    mesh_vtx_t *mv; int nmv, capmv; uint16_t *mi; int nmi, capmi;   /* [fxpic] OP_MESH */
    upload_t *up; int nup, capup;
    uint8_t *stage; size_t nstage, capstage;
    rect_t rect[MAX_RECTS]; int nrect;      /* nrect 0 = full screen */
    rect_t raw;                             /* [picture] this box keeps its own colours under a theme (x1 <= x0: none) */
    int npages, keep_y;                     /* keep_y: the blank row under page 0's glyph strip, -1 = none */
    dim_t *dim; int capdim;                 /* [optui] every page's size in this frame */
    gles_stats_t st;
};

struct gles {
    /* builder */
    int page, maxpages;
    page_t *pages; int npages, cappages;
    slot_t *slots; int capslots, nslots;    /* open addressing on the key pointer */
    gles_frame_t *f;
    rect_t raw;                             /* [picture] gles_raw: taken by the next frames */
    rect_t cull[MAX_RECTS]; int ncull;
    uint32_t test_tint;
    int warned_full;
    int sealed, nown;                       /* [optui] gles_seal */
    int gs_y, gs_used, ngb; gband_t gb[GS_BANDS]; uint8_t *gs;   /* the glyph strip: its first row in page 0 (gs = NULL: none) */
    /* GL side */
    const gl_api_t *gl;
    int w, h, fbo_on, no_window;
    unsigned winfbo;                        /* the window: 0 (testing: another FBO) */
    unsigned prog, fbo, fbotex, vbo, ibo, cvbo, *tex; int ntex, captex;
    dim_t *tdim; int captdim;               /* [optui] the textures' sizes */
    int u_scr, u_flip, u_tex, u_inv;
    unsigned tprog;                         /* [theme] the copy-through-theme program (0 = none: no theme on the GPU) */
    int t_scr, t_flip, t_tex, t_inv, t_ramp, t_lmad, t_acc, t_tk;
    int warned_theme;
    unsigned mprog, mvbo[3], mibo[3]; int m_scr, m_flip, mring; float flip;   /* [fxpic] OP_MESH: its program (0 = none) and buffers, taken in turn */
    boxes_t hist[HIST]; int nhist; long copied;
#if SP16_GPU_GBM
    unsigned vring[3], cring[3]; int ring, nring;  /* [gpu612] vertex buffers taken in turn, see gles_gl_draw */
    long vcap[3], ccap[3];                  /* [gpu612] their allocated sizes (vbo_put) */
    double big_at;                          /* [optui] the last upload into a big texture (ms) */
    gles_glprof_t prof;                     /* [gpu612] where gles_gl_draw's time goes (6.12 stats line) */
    int prof_finish;                        /* [gpu612] SP16_GPU_FINISH=1: glFinish after each frame (GPU time, test only) */
#endif
};

/* ---------------------------------------------------------------- small helpers */
static int grow(void **p, int *cap, int need, size_t sz)
{
    int nc;
    void *t;
    if (need <= *cap) return 0;
    nc = *cap ? *cap : 64;
    while (nc < need) nc *= 2;
    t = realloc(*p, (size_t)nc * sz);
    if (!t) return -1;
    *p = t; *cap = nc;
    return 0;
}

gles_t *gles_new(int page_size, int max_pages)
{
    gles_t *g = calloc(1, sizeof *g);
    if (!g) return NULL;
    g->page = page_size > 0 ? page_size : 2048;
    g->maxpages = max_pages > 0 ? max_pages : 8;
    return g;
}

void gles_set_page_size(gles_t *g, int page_size) { if (g->npages == 0 && page_size > 0) g->page = page_size; }

void gles_free(gles_t *g)
{
    int i;
    if (!g) return;
    for (i = 0; i < g->npages; i++) free(g->pages[i].sh);
    free(g->pages); free(g->slots); free(g->tex); free(g->tdim); free(g->gs);
    free(g);
}

gles_frame_t *gles_frame_new(void) { return calloc(1, sizeof(gles_frame_t)); }
void gles_frame_free(gles_frame_t *f)
{
    if (!f) return;
    free(f->mv); free(f->mi); free(f->v); free(f->b); free(f->up); free(f->stage); free(f->dim);
    free(f);
}
const gles_stats_t *gles_frame_stats(const gles_frame_t *f) { return &f->st; }
int gles_pages_used(const gles_t *g) { return g->npages; }
long gles_atlas_px(const gles_t *g) { long n = 0; int i; for (i = 0; i < g->npages; i++) n += g->pages[i].used; return n; }
void gles_test_tint(gles_t *g, uint32_t rgb) { g->test_tint = rgb; }
void gles_test_window(gles_t *g, unsigned fbo) { g->winfbo = fbo; g->no_window = 0; }

/* ---------------------------------------------------------------- slots (pointer -> atlas place) */
static unsigned hptr(const void *p) { uintptr_t v = (uintptr_t)p; v ^= v >> 13; v *= 0x9E3779B1u; return (unsigned)(v ^ (v >> 16)); }

static slot_t *slot_find(gles_t *g, const void *key)
{
    unsigned i;
    if (!g->capslots) return NULL;
    for (i = hptr(key) & (unsigned)(g->capslots - 1);; i = (i + 1) & (unsigned)(g->capslots - 1)) {
        if (!g->slots[i].key) return NULL;
        if (g->slots[i].key == key) return &g->slots[i];
    }
}

static slot_t *slot_add(gles_t *g, const void *key)
{
    unsigned i;
    if ((g->nslots + 1) * 2 > g->capslots) {                 /* keep it at most half full */
        int nc = g->capslots ? g->capslots * 2 : 1024, k;
        slot_t *o = g->slots, *n = calloc((size_t)nc, sizeof *n);
        if (!n) return NULL;
        g->slots = n;
        for (k = 0; k < g->capslots; k++)
            if (o[k].key) {
                for (i = hptr(o[k].key) & (unsigned)(nc - 1); n[i].key; i = (i + 1) & (unsigned)(nc - 1)) {}
                n[i] = o[k];
            }
        free(o);
        g->capslots = nc;
    }
    for (i = hptr(key) & (unsigned)(g->capslots - 1); g->slots[i].key; i = (i + 1) & (unsigned)(g->capslots - 1)) {}
    memset(&g->slots[i], 0, sizeof g->slots[i]);
    g->slots[i].key = key;
    g->nslots++;
    return &g->slots[i];
}

/* [bugfix] delete with a back-shift (linear probing): later keys of the same probe chain move up, none is lost */
static void slot_del(gles_t *g, slot_t *s)
{
    const unsigned mask = (unsigned)(g->capslots - 1);
    unsigned i = (unsigned)(s - g->slots), j = i, k;
    for (;;) {
        j = (j + 1) & mask;
        if (!g->slots[j].key) break;
        k = hptr(g->slots[j].key) & mask;
        if (i <= j ? (i < k && k <= j) : (i < k || k <= j)) continue;   /* its home is between the hole and it: stays */
        g->slots[i] = g->slots[j];
        i = j;
    }
    memset(&g->slots[i], 0, sizeof g->slots[i]);
    g->nslots--;
}

static int page_new(gles_t *g, int w, int h, int own)
{
    page_t *P;
    if (grow((void **)&g->pages, &g->cappages, g->npages + 1, sizeof(page_t))) return -1;
    P = &g->pages[g->npages];
    memset(P, 0, sizeof *P);
    P->w = w; P->h = h; P->own = own; P->closed = own;
    if (own) g->nown++;
    return g->npages++;
}

/* shelf packing with a 1-texel gutter: the best-fitting shelf of a page, else a new shelf, else the next page */
static int pack(gles_t *g, int w, int h, int *pg, int *px, int *py)
{
    const int W = w + 1, H = h + 1, side = g->sealed ? LATE_PAGE : g->page;
    int p, s;
    if (W > side || H > side) return -1;
    for (p = 0; p <= g->npages; p++) {
        page_t *P;
        int best = -1;
        if (p == g->npages) { if (g->npages - g->nown >= g->maxpages || page_new(g, side, side, 0) < 0) return -1; }
        P = &g->pages[p];
        if (P->closed) continue;
        for (s = 0; s < P->nsh; s++)
            if (P->sh[s].h >= H && P->sh[s].h <= H + H / 2 + 2 && P->sh[s].x + W <= P->w &&
                (best < 0 || P->sh[s].h < P->sh[best].h)) best = s;
        if (best < 0 && P->ybot + H <= P->h) {
            if (grow((void **)&P->sh, &P->capsh, P->nsh + 1, sizeof(shelf_t))) return -1;
            P->sh[P->nsh].y = P->ybot; P->sh[P->nsh].h = H; P->sh[P->nsh].x = 0;
            best = P->nsh++;
            P->ybot += H;
        }
        if (best < 0) continue;
        *pg = p; *px = P->sh[best].x; *py = P->sh[best].y;
        P->sh[best].x += W;
        P->used += (long)w * h;
        return 0;
    }
    return -1;
}

/* [optui] where a picture goes: after gles_seal a big or changing one gets a texture of its own */
static int place(gles_t *g, int w, int h, int dynamic, int *pg, int *px, int *py)
{
    if (g->sealed && (dynamic || w * h >= OWN_MIN || w >= LATE_PAGE || h >= LATE_PAGE) && (g->nown < OWN_MAX || w >= LATE_PAGE || h >= LATE_PAGE)) {
        if ((*pg = page_new(g, w, h, 1)) < 0) return -1;
        *px = *py = 0;
        g->pages[*pg].used = (long)w * h;
        return 0;
    }
    return pack(g, w, h, pg, px, py);
}

/* [optui] the start-up pictures are packed: see page_t */
void gles_seal(gles_t *g)
{
    int p;
    if (g->sealed) return;
    for (p = 0; p < g->npages; p++) {
        page_t *P = &g->pages[p];
        int h = P->ybot;
        if (p == 0 && h + GS_H + KEEP_H <= g->page && (g->gs = calloc((size_t)P->w, GS_H))) {
            g->gs_y = h; h += GS_H + KEEP_H; P->ybot = h; h += STILL_H;
        }
        h = (h + 63) & ~63;
        P->h = h < 64 ? 64 : h > g->page ? g->page : h;
        P->closed = p > 0 || !g->gs;
    }
    g->sealed = 1;
}

/* one more upload of w x h texels in the frame: where its R,G,B,A bytes go (NULL = no memory) */
static uint8_t *stage_room(gles_frame_t *f, int page, int x, int y, int w, int h)
{
    const size_t n = (size_t)w * h * 4;
    upload_t *u;
    if (f->nstage + n > f->capstage) {
        size_t nc = f->capstage ? f->capstage : 65536;
        uint8_t *t;
        while (nc < f->nstage + n) nc *= 2;
        t = realloc(f->stage, nc);
        if (!t) return NULL;
        f->stage = t; f->capstage = nc;
    }
    if (grow((void **)&f->up, &f->capup, f->nup + 1, sizeof(upload_t))) return NULL;
    u = &f->up[f->nup++];
    u->page = page; u->x = x; u->y = y; u->w = w; u->h = h; u->off = f->nstage;
    f->nstage += n;
    return f->stage + u->off;
}

/* staging: straight 0xAARRGGBB -> R,G,B,A bytes (GLES 2 has no BGRA upload in core) */
static int stage_upload(gles_t *g, slot_t *s, const uint32_t *px, const uint8_t *cov)
{
    gles_frame_t *f = g->f;
    /* [optui] a texture of its own is sent whole unless under a quarter of it changed: whole = no copy back out of the GPU first */
    const int part = px && s->dirty == 2 && !(g->pages[s->page].own && (long)(s->part.x1 - s->part.x0) * (s->part.y1 - s->part.y0) * 4 > (long)s->w * s->h), x0 = part ? s->part.x0 : 0, y0 = part ? s->part.y0 : 0;
    const int w = part ? s->part.x1 - x0 : s->w, h = part ? s->part.y1 - y0 : s->h;    /* [plaits-wide] the changed part */
    uint8_t *d = stage_room(f, s->page, s->x + x0, s->y + y0, w, h);
    int i, j;
    if (!d) return -1;
    if (px)
        for (j = 0; j < h; j++, d += 4 * w) {
            const uint32_t *q = px + (size_t)(y0 + j) * s->w + x0;
            i = 0;
#if defined(__ARM_NEON)
            for (; i + 16 <= w; i += 16) {                    /* [optui] 16 at a time: B, G, R, A bytes -> R, G, B, A */
                uint8x16x4_t v = vld4q_u8((const uint8_t *)(q + i));
                const uint8x16_t t = v.val[0];
                v.val[0] = v.val[2]; v.val[2] = t;
                vst4q_u8(d + 4 * i, v);
            }
#endif
            for (; i < w; i++) {
                const uint32_t p = q[i];
                d[4 * i] = (uint8_t)(p >> 16); d[4 * i + 1] = (uint8_t)(p >> 8); d[4 * i + 2] = (uint8_t)p; d[4 * i + 3] = (uint8_t)(p >> 24);
            }
        }
    else
        for (i = 0; i < s->w * s->h; i++) { d[4 * i] = d[4 * i + 1] = d[4 * i + 2] = 255; d[4 * i + 3] = cov[i]; }
    f->st.uploads++; f->st.upload_px += w * h;
    s->dirty = 0;
    return 0;
}

static slot_t *new_slot(gles_t *g, const image_t *im, slot_t *old, int dynamic)
{
    slot_t *s;
    int pg, x, y;
    if (place(g, im->w, im->h, dynamic, &pg, &x, &y)) {        /* [bugfix] a new area first; only then drop the old entry */
        if (!g->warned_full) { fprintf(stderr, "[sp16-mod] gpu: atlas full (%d pages of %d), %dx%d picture not drawn\n", g->npages, g->page, im->w, im->h); g->warned_full = 1; }
        return NULL;
    }
    if (old) slot_del(g, old);
    if (!(s = slot_add(g, im))) return NULL;
    s->page = pg; s->x = x; s->y = y; s->w = s->cw = im->w; s->h = s->ch = im->h;
    return stage_upload(g, s, im->px, NULL) ? NULL : s;
}

static slot_t *image_slot(gles_t *g, const image_t *im)
{
    slot_t *s;
    if (im->w <= 0 || im->h <= 0) return NULL;                 /* [bugfix] nothing to draw: its slot (if any) stays */
    s = slot_find(g, im);
    if (!s) return new_slot(g, im, NULL, 0);
    if (s->w != im->w || s->h != im->h) {                      /* resized */
        page_t *P = &g->pages[s->page];
        if (P->own) {                                          /* [optui] its texture takes the new size (gles_gl_draw) */
            P->w = im->w; P->h = im->h; P->used = (long)im->w * im->h;
            s->w = s->cw = im->w; s->h = s->ch = im->h; s->dirty = 1;
        } else if (im->w <= s->cw && im->h <= s->ch) { s->w = im->w; s->h = im->h; s->dirty = 1; }   /* [bugfix] fits its old area */
        else return new_slot(g, im, s, 1);
    }
    if (s->dirty) {
        if (g->sealed && !g->pages[s->page].own && g->nown < OWN_MAX) return new_slot(g, im, s, 1);   /* [optui] it changes: its own texture */
        if (stage_upload(g, s, im->px, NULL)) return NULL;
    }
    return s;
}

/* [optui] a place in the glyph strip (x, y in page 0), or -1 */
static int glyph_strip(gles_t *g, int w, int h, const uint8_t *cov, int *px, int *py)
{
    const int W = g->pages[0].w;
    int c, i, r;
    gband_t *b = NULL;
    if (!g->gs || w + 1 > W) return -1;
    for (c = 0; c < (int)(sizeof GS_CLASS / sizeof *GS_CLASS) && h > GS_CLASS[c]; c++) {}
    if (c == (int)(sizeof GS_CLASS / sizeof *GS_CLASS)) return -1;
    for (i = 0; i < g->ngb; i++) if (g->gb[i].cls == c && g->gb[i].x + w + 1 <= W) { b = &g->gb[i]; break; }
    if (!b) {
        if (g->ngb == GS_BANDS || g->gs_used + GS_CLASS[c] + 1 > GS_H) return -1;
        b = &g->gb[g->ngb++];
        b->cls = c; b->y = g->gs_used; b->x = 0; b->d0 = b->d1 = -1;
        g->gs_used += GS_CLASS[c] + 1;
    }
    for (r = 0; r < h; r++) memcpy(g->gs + (size_t)(b->y + r) * W + b->x, cov + (size_t)r * w, (size_t)w);
    *px = b->x; *py = g->gs_y + b->y;
    if (b->d0 < 0) b->d0 = b->x;
    b->x += w + 1;
    b->d1 = b->x;
    g->pages[0].used += (long)w * h;
    return 0;
}

static slot_t *glyph_slot(gles_t *g, const text_glyph_t *t)
{
    slot_t *s = slot_find(g, t->bm);
    int pg = 0, x, y, strip;
    if (s) return s;
    strip = !glyph_strip(g, t->w, t->h, t->bm, &x, &y);
    if (!strip && pack(g, t->w, t->h, &pg, &x, &y)) return NULL;
    s = slot_add(g, t->bm);
    if (!s) return NULL;
    s->page = pg; s->x = x; s->y = y; s->w = s->cw = t->w; s->h = s->ch = t->h;
    if (strip) { g->f->st.uploads++; g->f->st.upload_px += t->w * t->h; return s; }   /* sent by gles_end, band by band */
    if (stage_upload(g, s, NULL, t->bm)) return NULL;
    return s;
}
/* [optui] a character drawn later, made and placed now (0: it is there; between gles_begin and gles_end) */
int gles_reserve_glyph(gles_t *g, unsigned ch, int size, int xscale)
{
    text_glyph_t t;
    int rc = -1;
    text_set_xscale(xscale);
    if (text_glyph(ch, size, &t) == 0) rc = !t.bm || t.w <= 0 || t.h <= 0 || glyph_slot(g, &t) ? 0 : -1;
    text_set_xscale(100);
    return rc;
}

void gles_dynamic(gles_t *g, const image_t *im) { slot_t *s = slot_find(g, im); if (s) s->dirty = 1; }
void gles_dynamic_part(gles_t *g, const image_t *im, int x, int y, int w, int h)
{
    slot_t *s = slot_find(g, im);
    if (!s || s->dirty == 1) return;                             /* not in the atlas yet / all of it goes up anyway */
    if (s->w != im->w || s->h != im->h) { s->dirty = 1; return; }
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > s->w) w = s->w - x;
    if (y + h > s->h) h = s->h - y;
    if (w <= 0 || h <= 0) return;
    if (s->dirty != 2) { s->dirty = 2; s->part.x0 = x; s->part.y0 = y; s->part.x1 = x + w; s->part.y1 = y + h; return; }
    if (x < s->part.x0) s->part.x0 = x;
    if (y < s->part.y0) s->part.y0 = y;
    if (x + w > s->part.x1) s->part.x1 = x + w;
    if (y + h > s->part.y1) s->part.y1 = y + h;
}
void gles_raw(gles_t *g, int x0, int y0, int x1, int y1) { g->raw.x0 = x0; g->raw.y0 = y0; g->raw.x1 = x1; g->raw.y1 = y1; }
int gles_reserve(gles_t *g, const image_t *im) { return im && image_slot(g, im) ? 0 : -1; }

/* ---------------------------------------------------------------- frame building */
void gles_begin(gles_t *g, gles_frame_t *f, const rect_t *damage, int n)
{
    int i;
    g->f = f;
    f->raw = g->raw;
    f->nq = f->nb = f->nup = f->nmv = f->nmi = 0; f->nstage = 0;
    memset(&f->st, 0, sizeof f->st);
    if (n > MAX_RECTS) {                                        /* too many: their bounding box */
        rect_t u = damage[0];
        for (i = 1; i < n; i++) {
            if (damage[i].x0 < u.x0) u.x0 = damage[i].x0;
            if (damage[i].y0 < u.y0) u.y0 = damage[i].y0;
            if (damage[i].x1 > u.x1) u.x1 = damage[i].x1;
            if (damage[i].y1 > u.y1) u.y1 = damage[i].y1;
        }
        f->rect[0] = u; n = 1;
    } else for (i = 0; i < n; i++) f->rect[i] = damage[i];
    f->nrect = 0;
    for (i = 0; i < n; i++) {                                   /* clamp to the screen, drop empty ones */
        rect_t r = f->rect[i];
        if (r.x0 < 0) r.x0 = 0;
        if (r.y0 < 0) r.y0 = 0;
        if (r.x1 > SCREEN_W) r.x1 = SCREEN_W;
        if (r.y1 > SCREEN_H) r.y1 = SCREEN_H;
        if (r.x0 < r.x1 && r.y0 < r.y1) f->rect[f->nrect++] = r;
    }
    if (n > 0 && f->nrect == 0) { f->rect[0].x0 = f->rect[0].y0 = f->rect[0].x1 = f->rect[0].y1 = 0; f->nrect = -1; }   /* nothing to draw */
    g->ncull = f->nrect;
    for (i = 0; i < f->nrect; i++) g->cull[i] = f->rect[i];
    f->st.rects = f->nrect < 0 ? 0 : f->nrect;
}

void gles_end(gles_t *g)
{
    int i, r, c;
    for (i = 0; i < g->ngb; i++) {                              /* [optui] the new glyphs, a rectangle per band */
        gband_t *b = &g->gb[i];
        const int w = b->d1 - b->d0, h = GS_CLASS[b->cls], W = g->pages[0].w;
        uint8_t *d;
        if (b->d0 < 0) continue;
        if ((d = stage_room(g->f, 0, b->d0, g->gs_y + b->y, w, h)))
            for (r = 0; r < h; r++) {
                const uint8_t *q = g->gs + (size_t)(b->y + r) * W + b->d0;
                for (c = 0; c < w; c++, d += 4) { d[0] = d[1] = d[2] = 255; d[3] = q[c]; }
            }
        b->d0 = b->d1 = -1;
    }
    if (g->npages && !grow((void **)&g->f->dim, &g->f->capdim, g->npages, sizeof(dim_t)))
        for (i = 0; i < g->npages; i++) { g->f->dim[i].w = g->pages[i].w; g->f->dim[i].h = g->pages[i].h; }
    g->f->npages = g->npages;
    g->f->keep_y = g->gs ? g->gs_y + GS_H : -1;
    g->f->st.quads = g->f->nq;
    g->f->st.batches = g->f->nb;
    g->f = NULL;
}

static int visible(const gles_t *g, int x0, int y0, int x1, int y1)
{
    int i;
    if (x1 <= 0 || y1 <= 0 || x0 >= SCREEN_W || y0 >= SCREEN_H || x0 >= x1 || y0 >= y1) return 0;
    if (g->ncull == 0) return 1;
    for (i = 0; i < g->ncull; i++)
        if (x0 < g->cull[i].x1 && x1 > g->cull[i].x0 && y0 < g->cull[i].y1 && y1 > g->cull[i].y0) return 1;
    return 0;
}

int gles_hit(const gles_t *g, int x0, int y0, int x1, int y1) { return visible(g, x0, y0, x1, y1); }

/* one quad: screen box x0..x1, y0..y1; local texel coords at the box corners lx0..; the rest per vertex */
static void quad(gles_t *g, int page, int mode, float x0, float y0, float x1, float y1, float lx0, float ly0,
                 const slot_t *s, uint32_t rgb, float param, const float xf[4], const float xf2[4])
{
    gles_frame_t *f = g->f;
    float *v;
    int k;
    /* [picture] the shader's alpha is floor(a * opacity / 100): the unit's GC2000 divides by multiplying with 1/100, so 255 at
     * 100 came out as 254: "opaque" pictures let 1/255 of the old picture through, and moving engine scenes left faint
     * squares behind. A hair above 100 is exact again (255 * 100.01 / 100 = 255.03); no shader change */
    if (mode != M_FILL && param == 100.0f) param = 100.01f;
    if (grow((void **)&f->v, &f->capq, f->nq + 1, sizeof(float) * FLOATS_PER_VERT * VERTS_PER_QUAD)) return;
    if (f->nb == 0 || f->b[f->nb - 1].mesh || (page >= 0 && f->b[f->nb - 1].page >= 0 && f->b[f->nb - 1].page != page) ||
        f->b[f->nb - 1].n >= MAX_QUADS_PER_DRAW) {
        if (grow((void **)&f->b, &f->capb, f->nb + 1, sizeof(batch_t))) return;
        f->b[f->nb].page = page; f->b[f->nb].first = f->nq; f->b[f->nb].n = 0; f->b[f->nb].mesh = 0;
        f->nb++;
    } else if (page >= 0 && f->b[f->nb - 1].page < 0) f->b[f->nb - 1].page = page;
    v = f->v + (size_t)f->nq * FLOATS_PER_VERT * VERTS_PER_QUAD;
    for (k = 0; k < 4; k++) {
        const float px = (k & 1) ? x1 : x0, py = (k & 2) ? y1 : y0;
        float *o = v + k * FLOATS_PER_VERT;
        o[0] = px; o[1] = py;
        o[2] = lx0 + (px - x0); o[3] = ly0 + (py - y0);
        o[4] = s ? (float)s->x : 0; o[5] = s ? (float)s->y : 0; o[6] = s ? (float)s->w : 1; o[7] = s ? (float)s->h : 1;
        o[8] = (float)(rgb >> 16 & 255); o[9] = (float)(rgb >> 8 & 255); o[10] = (float)(rgb & 255); o[11] = param;
        o[12] = xf ? xf[0] : 0; o[13] = xf ? xf[1] : 0; o[14] = xf ? xf[2] : 0; o[15] = (float)mode;
        o[16] = xf2 ? xf2[0] : 0; o[17] = xf2 ? xf2[1] : 0; o[18] = xf2 ? xf2[2] : 0; o[19] = xf2 ? xf2[3] : 0;
    }
    f->nq++;
    {
        batch_t *b = &f->b[f->nb - 1];
        if (b->n++ == 0) { b->x0 = x0; b->y0 = y0; b->x1 = x1; b->y1 = y1; }
        else { if (x0 < b->x0) b->x0 = x0; if (y0 < b->y0) b->y0 = y0; if (x1 > b->x1) b->x1 = x1; if (y1 > b->y1) b->y1 = y1; }
    }
}

/* [fxpic] a mesh = a batch of its own (its indices count from its own first vertex) */
static void mesh_op(gles_t *g, const draw_op_t *o)
{
    gles_frame_t *f = g->f;
    const mesh_t *m = o->mesh;
    batch_t *b;
    if (!m || m->nv <= 0 || m->ni <= 0) return;
    if (!visible(g, o->x, o->y, o->x + o->w, o->y + o->h)) { f->st.culled++; return; }
    if (grow((void **)&f->mv, &f->capmv, f->nmv + m->nv, sizeof *f->mv) || grow((void **)&f->mi, &f->capmi, f->nmi + m->ni, sizeof *f->mi) ||
        grow((void **)&f->b, &f->capb, f->nb + 1, sizeof(batch_t))) return;
    memcpy(f->mv + f->nmv, m->v, (size_t)m->nv * sizeof *m->v);
    memcpy(f->mi + f->nmi, m->i, (size_t)m->ni * sizeof *m->i);
    b = &f->b[f->nb++];
    b->page = -1; b->mesh = 1; b->first = f->nmi; b->n = m->ni; b->no = m->no; b->vfirst = f->nmv;
    b->x0 = (float)o->x; b->y0 = (float)o->y; b->x1 = (float)(o->x + o->w); b->y1 = (float)(o->y + o->h);
    f->nmv += m->nv; f->nmi += m->ni;
}

static uint32_t tint_of(const gles_t *g, uint32_t tint)
{
    uint32_t t = tint ? tint & 0xffffff : 0xffffff;
    if (g->test_tint) {                                    /* testing: multiply on top, same rounding as a tint */
        const uint32_t a = g->test_tint;
        t = (((t >> 16 & 255) * (a >> 16 & 255) + 127) / 255) << 16 | (((t >> 8 & 255) * (a >> 8 & 255) + 127) / 255) << 8 |
            (((t & 255) * (a & 255) + 127) / 255);
    }
    return t;
}

/* a picture (or glyph) box at x,y of size w x h, local coords from lx, ly, clipped to the clip box */
static void pic_box(gles_t *g, const slot_t *s, int x, int y, int w, int h, int lx, int ly, uint32_t rgb, int opacity,
                    int cx0, int cy0, int cx1, int cy1)
{
    int x0 = x, y0 = y, x1 = x + w, y1 = y + h;
    if (x0 < cx0) x0 = cx0;
    if (y0 < cy0) y0 = cy0;
    if (x1 > cx1) x1 = cx1;
    if (y1 > cy1) y1 = cy1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > SCREEN_W) x1 = SCREEN_W;
    if (y1 > SCREEN_H) y1 = SCREEN_H;
    if (!visible(g, x0, y0, x1, y1)) { g->f->st.culled++; return; }
    quad(g, s->page, M_PIC, (float)x0, (float)y0, (float)x1, (float)y1, (float)(lx + x0 - x), (float)(ly + y0 - y), s, rgb,
         (float)opacity, NULL, NULL);
}

/* text exactly as render_c.c + text.c lay it out */
static void text_op(gles_t *g, const draw_op_t *o)
{
    int cx0 = -(1 << 30), cy0 = -(1 << 30), cx1 = 1 << 30, cy1 = 1 << 30;
    char b[96];
    const char *str = o->text;
    long pen26;
    int tw, x0;
    if (!str || !*str) return;
    text_set_xscale(o->xscale);
    if (o->h > 0) { cx0 = o->x; cy0 = (o->clip_y ? o->clip_y : o->y - o->h) - 8; cx1 = cx0 + o->w; cy1 = cy0 + o->h + 16; }
    if (o->ellipsis && text_width(o->text, o->size) > o->w) {
        size_t n = strlen(o->text);
        if (n > sizeof b - 4) n = text_cut(o->text, sizeof b - 4);
        while (n > 0) {
            memcpy(b, o->text, n); strcpy(b + n, "...");
            if (text_width(b, o->size) <= o->w) break;
            n = text_cut(o->text, n - 1);
        }
        if (n == 0) strcpy(b, "...");
        str = b;
    }
    tw = text_width(str, o->size);
    x0 = o->x;
    if (o->align == 1) x0 = o->x + (o->w - tw) / 2;
    else if (o->align == 2) x0 = o->x + o->w - tw;
    pen26 = (long)x0 << 6;
    while (*str) {
        text_glyph_t t;
        if (text_glyph(text_next(&str), o->size, &t) == 0) {
            if (t.bm && t.w > 0 && t.h > 0) {
                const int gx = (int)((pen26 + 32) >> 6) + t.left, gy = o->y - t.top;
                int vx0 = gx > cx0 ? gx : cx0, vy0 = gy > cy0 ? gy : cy0;
                int vx1 = gx + t.w < cx1 ? gx + t.w : cx1, vy1 = gy + t.h < cy1 ? gy + t.h : cy1;
                if (visible(g, vx0, vy0, vx1, vy1)) {
                    const slot_t *s = glyph_slot(g, &t);
                    if (s) pic_box(g, s, gx, gy, t.w, t.h, 0, 0, o->argb & 0xffffff, 100, cx0, cy0, cx1, cy1);
                } else g->f->st.culled++;
            }
            pen26 += t.adv26;
        }
    }
    text_set_xscale(100);
}

static void xf_op(gles_t *g, const draw_op_t *o, const slot_t *s)
{
    const float PI = 3.14159265f;
    const float ra = o->angle * PI / 180.0f, cs = cosf(ra), sn = sinf(ra);
    float cx[4], cy[4], xf[4], xf2[4];
    int x0 = SCREEN_W, y0 = SCREEN_H, x1 = 0, y1 = 0, k;
    const image_t *im = o->im;
    cx[0] = (float)o->x; cy[0] = (float)o->y; cx[1] = (float)(o->x + im->w); cy[1] = (float)o->y;
    cx[2] = (float)o->x; cy[2] = (float)(o->y + im->h); cx[3] = (float)(o->x + im->w); cy[3] = (float)(o->y + im->h);
    for (k = 0; k < 4; k++) {                                /* the turned picture's box, as gfx_blit_xf */
        const float dx = cx[k] - o->px, dy = cy[k] - o->py;
        const float tx = o->px + dx * cs - dy * sn, ty = o->py + dx * sn + dy * cs;
        if ((int)floorf(tx) < x0) x0 = (int)floorf(tx);
        if ((int)floorf(ty) < y0) y0 = (int)floorf(ty);
        if ((int)ceilf(tx) + 1 > x1) x1 = (int)ceilf(tx) + 1;
        if ((int)ceilf(ty) + 1 > y1) y1 = (int)ceilf(ty) + 1;
    }
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > SCREEN_W) x1 = SCREEN_W;
    if (y1 > SCREEN_H) y1 = SCREEN_H;
    if (!visible(g, x0, y0, x1, y1)) { g->f->st.culled++; return; }
    xf[0] = o->px; xf[1] = o->py; xf[2] = o->angle; xf[3] = 0;
    xf2[0] = (float)o->x; xf2[1] = (float)o->y; xf2[2] = o->arc_from; xf2[3] = o->arc_to;
    quad(g, s->page, M_XF, (float)x0, (float)y0, (float)x1, (float)y1, 0, 0, s, tint_of(g, o->tint), (float)o->opacity, xf, xf2);
}

void gles_emit(void *ctx, const draw_op_t *o)
{
    gles_t *g = ctx;
    if (!g->f) return;
    switch (o->kind) {
    case OP_FILL: {
        int x0 = o->x, y0 = o->y, x1 = o->x + o->w, y1 = o->y + o->h;
        if (o->w <= 0 || o->h <= 0) return;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > SCREEN_W) x1 = SCREEN_W;
        if (y1 > SCREEN_H) y1 = SCREEN_H;
        if (!visible(g, x0, y0, x1, y1)) { g->f->st.culled++; return; }
        quad(g, -1, M_FILL, (float)x0, (float)y0, (float)x1, (float)y1, 0, 0, NULL, o->argb & 0xffffff, (float)(o->argb >> 24), NULL, NULL);
        break;
    }
    case OP_IMAGE: {
        const slot_t *s;
        if (!o->im || o->w <= 0 || o->h <= 0) return;
        if (!visible(g, o->x, o->y, o->x + o->w, o->y + o->h)) { g->f->st.culled++; return; }
        s = image_slot(g, o->im);
        if (s && o->zoom > 1) {                                /* [plaits-screen] zoomed: the texel coordinate runs 1/zoom
                                                                * per screen pixel; pixel centres land inside a texel, the
                                                                * shader's floor() picks it (nearest), no new shader */
            const float k = 1.0f / (float)o->zoom;
            float *v;
            int i;
            const int nq = g->f->nq;
            quad(g, s->page, M_PIC, (float)o->x, (float)o->y, (float)(o->x + o->im->w * o->zoom), (float)(o->y + o->im->h * o->zoom), 0, 0, s,
                 tint_of(g, o->tint), (float)o->opacity, NULL, NULL);
            if (g->f->nq == nq) break;
            v = g->f->v + (size_t)nq * FLOATS_PER_VERT * VERTS_PER_QUAD;
            for (i = 0; i < 4; i++) { v[i * FLOATS_PER_VERT + 2] *= k; v[i * FLOATS_PER_VERT + 3] *= k; }
        } else
        if (s) pic_box(g, s, o->x, o->y, o->w, o->h, o->sx, o->sy, tint_of(g, o->tint), o->opacity, -(1 << 30), -(1 << 30), 1 << 30, 1 << 30);
        break;
    }
    case OP_IMAGE_XF: {
        const slot_t *s;
        if (!o->im) return;
        s = image_slot(g, o->im);
        if (s) xf_op(g, o, s);
        break;
    }
    case OP_MESH: mesh_op(g, o); break;                         /* [fxpic] */
    case OP_TEXT:
        text_op(g, o);
        break;
    }
}

/* ---------------------------------------------------------------- GL side */
static const char *VS =
    "attribute vec2 a_pos;\n"
    "attribute vec2 a_loc;\n"
    "attribute vec4 a_rect;\n"
    "attribute vec4 a_col;\n"
    "attribute vec4 a_xf;\n"
    "attribute vec4 a_xf2;\n"
    "uniform vec2 u_scr;\n"
    "uniform float u_flip;\n"
    "varying vec4 v_pl;\n"     /* screen xy, local xy */
    "varying vec4 v_rect;\n"   /* atlas x, y, w, h (texels) */
    "varying vec4 v_col;\n"    /* tint rgb 0..255, opacity % (fill: alpha 0..255) */
    "varying vec4 v_rot;\n"    /* pivot xy, cos, sin */
    "varying vec4 v_pie;\n"    /* from / to directions */
    "varying vec4 v_misc;\n"   /* picture origin xy, mode, pie kind */
    "void main() {\n"
    "  vec2 n = a_pos / u_scr * 2.0 - 1.0;\n"
    "  gl_Position = vec4(n.x, n.y * u_flip, 0.0, 1.0);\n"
    "  v_pl = vec4(a_pos, a_loc);\n"
    "  v_rect = a_rect;\n"
    "  v_col = a_col;\n"
    "  float ra = a_xf.z * 3.14159265 / 180.0;\n"
    "  v_rot = vec4(a_xf.xy, cos(ra), sin(ra));\n"
    "  float f = a_xf2.z * 3.14159265 / 180.0, t = a_xf2.w * 3.14159265 / 180.0;\n"
    "  v_pie = vec4(sin(f), -cos(f), sin(t), -cos(t));\n"
    "  float sw = a_xf2.w - a_xf2.z;\n"
    "  v_misc = vec4(a_xf2.xy, a_xf.w, sw <= 0.0 ? 0.0 : (sw >= 360.0 ? 3.0 : (sw <= 180.0 ? 1.0 : 2.0)));\n"
    "}\n";

/* [fxpic] OP_MESH: position and colour, nothing else (the soft edges are in the vertices' alpha) */
static const char *VS_MESH =
    "attribute vec2 a_pos;\n"
    "attribute vec4 a_col;\n"
    "uniform vec2 u_scr;\n"
    "uniform float u_flip;\n"
    "varying vec4 v_c;\n"
    "void main() {\n"
    "  vec2 n = a_pos / u_scr * 2.0 - 1.0;\n"
    "  gl_Position = vec4(n.x, n.y * u_flip, 0.0, 1.0);\n"
    "  v_c = a_col;\n"
    "}\n";
static const char *FS_MESH =
    "varying vec4 v_c;\n"
    "void main() { gl_FragColor = v_c; }\n";

static const char *FS =
    "uniform sampler2D u_tex;\n"
    "uniform vec2 u_inv;\n"
    "varying vec4 v_pl;\n"
    "varying vec4 v_rect;\n"
    "varying vec4 v_col;\n"
    "varying vec4 v_rot;\n"
    "varying vec4 v_pie;\n"
    "varying vec4 v_misc;\n"
    "vec4 texel(vec2 t) { return floor(texture2D(u_tex, (v_rect.xy + t + 0.5) * u_inv) * 255.0 + 0.5); }\n"
    "vec3 tinted(vec3 s) { return floor((s * v_col.rgb + 127.0) / 255.0); }\n"
    "vec4 tap(vec2 q, float w) {\n"
    "  if (q.x < 0.0 || q.y < 0.0 || q.x >= v_rect.z || q.y >= v_rect.w) return vec4(0.0);\n"
    "  vec4 c = texel(q);\n"
    "  float a = c.a * w;\n"
    "  return vec4(a, tinted(c.rgb) * a);\n"
    "}\n"
    "void main() {\n"
    "  float mode = v_misc.z;\n"
    "  if (mode < 0.5) { gl_FragColor = v_col / 255.0; return; }\n"
    "  if (mode < 1.5) {\n"
    "    vec4 c = texel(mod(floor(v_pl.zw), v_rect.zw));\n"
    "    gl_FragColor = vec4(tinted(c.rgb), floor(c.a * v_col.a / 100.0)) / 255.0;\n"
    "    return;\n"
    "  }\n"
    "  vec2 d = v_pl.xy - v_rot.xy;\n"
    "  if (v_misc.w > 0.5 && v_misc.w < 2.5) {\n"
    "    float s1 = v_pie.x * d.y - v_pie.y * d.x;\n"
    "    float s2 = d.x * v_pie.w - d.y * v_pie.z;\n"
    "    bool inside = v_misc.w < 1.5 ? (s1 >= 0.0 && s2 >= 0.0) : (s1 >= 0.0 || s2 >= 0.0);\n"
    "    if (!inside) discard;\n"
    "  }\n"
    "  vec2 s = vec2(v_rot.x + d.x * v_rot.z + d.y * v_rot.w - v_misc.x - 0.5,\n"
    "                v_rot.y - d.x * v_rot.w + d.y * v_rot.z - v_misc.y - 0.5);\n"
    "  vec2 i0 = floor(s), fr = s - i0;\n"
    "  if (i0.x < -1.0 || i0.y < -1.0 || i0.x >= v_rect.z || i0.y >= v_rect.w) discard;\n"
    "  vec4 acc = tap(i0, (1.0 - fr.x) * (1.0 - fr.y)) + tap(i0 + vec2(1.0, 0.0), fr.x * (1.0 - fr.y))\n"
    "           + tap(i0 + vec2(0.0, 1.0), (1.0 - fr.x) * fr.y) + tap(i0 + vec2(1.0, 1.0), fr.x * fr.y);\n"
    "  if (acc.x <= 0.5) discard;\n"
    "  gl_FragColor = vec4(floor(acc.yzw / acc.x + 0.5), floor(floor(acc.x + 0.5) * v_col.a / 100.0)) / 255.0;\n"
    "}\n";

/* [theme] the kept-frame copy through the theme: a separate small program (adding this to FS broke the rotated knob
 * pictures on the unit's Vivante compiler, 2026-12-08). Same maths as src/theme.c theme_map_with. */
static const char *FS_THEME =
    "uniform sampler2D u_tex;\n"
    "uniform vec2 u_inv;\n"
    "varying vec4 v_pl;\n"
    "varying vec4 v_rect;\n"
    "uniform vec3 u_ramp;\n"
    "uniform vec3 u_lmad;\n"
    "uniform vec3 u_acc;\n"
    "uniform vec4 u_tk;\n"
    "vec3 themed(vec3 c) {\n"
    "  vec3 SB = vec3(-0.6322, 0.1792, 0.7539);\n"
    "  float L = dot(c, vec3(0.30078125, 0.5859375, 0.11328125));\n"
    "  vec3 d = c - L;\n"
    "  float mx = max(c.r, max(c.g, c.b)), ch = mx - min(c.r, min(c.g, c.b));\n"
    "  float s = dot(d, SB), dn2 = dot(d, d);\n"
    "  float cv = dn2 > 0.25 ? s / sqrt(dn2) : 0.0;\n"
    "  float al = clamp((cv - 0.80) / 0.12, 0.0, 1.0);\n"
    "  float lo = 40.0 + 32.0 * al, hi = 72.0 + 48.0 * al;\n"
    "  float w = clamp((hi - ch) / (hi - lo), 0.0, 1.0);\n"
    "  float slim = 0.62;\n"
    "  if (ch > 0.0 && c.b >= c.r && c.b >= c.g) { float h = 240.0 + 60.0 * (c.r - c.g) / ch; if (h >= 199.0 && h <= 209.0) slim = 0.72; }\n"
    "  if (mx > 0.0) w *= clamp((slim - ch / mx) / 0.10, 0.0, 1.0);\n"
    "  float sp = clamp(s - 10.0, 0.0, 24.0);\n"
    "  float Lp = L + sp * u_tk.x;\n"
    "  float Lq = clamp(max(Lp * u_lmad.x, Lp * u_lmad.y + u_lmad.z), 0.0, 255.0);\n"
    "  vec3 th = Lq * u_ramp + sp * u_tk.y * u_acc + (d - sp * SB) * u_tk.z;\n"
    "  return clamp(floor(c * u_tk.w * (1.0 - w) + th * w + 0.5), 0.0, 255.0);\n"
    "}\n"
    "void main() {\n"
    "  vec2 t = mod(floor(v_pl.zw), v_rect.zw);\n"
    "  vec4 c = floor(texture2D(u_tex, (v_rect.xy + t + 0.5) * u_inv) * 255.0 + 0.5);\n"
    "  gl_FragColor = vec4(themed(c.rgb), 255.0) / 255.0;\n"
    "}\n";

static unsigned compile(const gl_api_t *gl, unsigned kind, const char *src, char *err, int errn)
{
    const char *pre_es_v = "precision highp float;\n";
    const char *pre_es_f = "#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#else\nprecision mediump float;\n#endif\n";
    const char *pre_gl = "#version 120\n";
    const char *srcs[2];
    unsigned s = gl->CreateShader(kind);
    int ok = 0;
    srcs[0] = gl->desktop ? pre_gl : kind == GLV_VERTEX_SHADER ? pre_es_v : pre_es_f;
    srcs[1] = src;
    gl->ShaderSource(s, 2, srcs, NULL);
    gl->CompileShader(s);
    gl->GetShaderiv(s, GLV_COMPILE_STATUS, &ok);
    if (!ok) {
        int n = 0;
        char log[512] = "";
        gl->GetShaderInfoLog(s, sizeof log, &n, log);
        snprintf(err, (size_t)errn, "%s shader: %s", kind == GLV_VERTEX_SHADER ? "vertex" : "fragment", log);
        gl->DeleteShader(s);
        return 0;
    }
    return s;
}

static void cut(char *dst, size_t n, const unsigned char *s) { snprintf(dst, n, "%s", s ? (const char *)s : "?"); }

int gles_gl_init(gles_t *g, const gl_api_t *gl, int w, int h, int want_fbo, gles_caps_t *caps, char *err, int errn)
{
    static const char *attrs[6] = {"a_pos", "a_loc", "a_rect", "a_col", "a_xf", "a_xf2"};
    unsigned vs, fs;
    int ok = 0, i;
    unsigned short *idx;
    g->gl = gl; g->w = w; g->h = h;
#if SP16_GPU_GBM
    g->prof_finish = getenv("SP16_GPU_FINISH") && getenv("SP16_GPU_FINISH")[0] == '1';
#endif
    g->no_window = (want_fbo & GLES_NO_WINDOW) != 0;
    memset(caps, 0, sizeof *caps);
    gl->GetIntegerv(GLV_MAX_TEXTURE_SIZE, &caps->max_tex);
    cut(caps->vendor, sizeof caps->vendor, gl->GetString(GLV_VENDOR));
    cut(caps->renderer, sizeof caps->renderer, gl->GetString(GLV_RENDERER));
    cut(caps->version, sizeof caps->version, gl->GetString(GLV_VERSION));
    cut(caps->ext, sizeof caps->ext, gl->GetString(GLV_EXTENSIONS));
    caps->highp = 1;
    if (gl->GetShaderPrecisionFormat && !gl->desktop) {
        int range[2] = {0, 0}, prec = 0;
        gl->GetShaderPrecisionFormat(GLV_FRAGMENT_SHADER, GLV_HIGH_FLOAT, range, &prec);
        caps->highp_bits = prec;
        caps->highp = prec > 0;
    }
    if (caps->max_tex > 0 && g->page > caps->max_tex && g->npages == 0) g->page = caps->max_tex;
    caps->page = g->page;
    vs = compile(gl, GLV_VERTEX_SHADER, VS, err, errn);
    if (!vs) return -1;
    fs = compile(gl, GLV_FRAGMENT_SHADER, FS, err, errn);
    if (!fs) return -1;
    g->prog = gl->CreateProgram();
    gl->AttachShader(g->prog, vs); gl->AttachShader(g->prog, fs);
    for (i = 0; i < 6; i++) gl->BindAttribLocation(g->prog, (unsigned)i, attrs[i]);
    gl->LinkProgram(g->prog);
    gl->GetProgramiv(g->prog, GLV_LINK_STATUS, &ok);
    gl->DeleteShader(vs); gl->DeleteShader(fs);
    if (!ok) {
        int n = 0;
        char log[512] = "";
        gl->GetProgramInfoLog(g->prog, sizeof log, &n, log);
        snprintf(err, (size_t)errn, "link: %s", log);
        return -1;
    }
    gl->UseProgram(g->prog);
    g->u_scr = gl->GetUniformLocation(g->prog, "u_scr");
    g->u_flip = gl->GetUniformLocation(g->prog, "u_flip");
    g->u_tex = gl->GetUniformLocation(g->prog, "u_tex");
    g->u_inv = gl->GetUniformLocation(g->prog, "u_inv");
    gl->Uniform2f(g->u_scr, (float)w, (float)h);
    gl->Uniform1i(g->u_tex, 0);
    {   /* [theme] separate program; any failure only means themes are not drawn on the GPU (logged) */
        char terr[300] = "";
        unsigned tvs = compile(gl, GLV_VERTEX_SHADER, VS, terr, sizeof terr), tfs = tvs ? compile(gl, GLV_FRAGMENT_SHADER, FS_THEME, terr, sizeof terr) : 0;
        int tok = 0;
        if (tvs && tfs) {
            g->tprog = gl->CreateProgram();
            gl->AttachShader(g->tprog, tvs); gl->AttachShader(g->tprog, tfs);
            for (i = 0; i < 6; i++) gl->BindAttribLocation(g->tprog, (unsigned)i, attrs[i]);
            gl->LinkProgram(g->tprog);
            gl->GetProgramiv(g->tprog, GLV_LINK_STATUS, &tok);
        }
        if (tvs) gl->DeleteShader(tvs);
        if (tfs) gl->DeleteShader(tfs);
        if (!tok) {
            fprintf(stderr, "[sp16-mod] gpu: theme program not usable (%s): themes not drawn on the GPU\n", terr[0] ? terr : "link failed");
            if (g->tprog) gl->DeleteProgram(g->tprog);
            g->tprog = 0;
        } else {
            gl->UseProgram(g->tprog);
            g->t_scr = gl->GetUniformLocation(g->tprog, "u_scr"); g->t_flip = gl->GetUniformLocation(g->tprog, "u_flip");
            g->t_tex = gl->GetUniformLocation(g->tprog, "u_tex"); g->t_inv = gl->GetUniformLocation(g->tprog, "u_inv");
            g->t_ramp = gl->GetUniformLocation(g->tprog, "u_ramp"); g->t_lmad = gl->GetUniformLocation(g->tprog, "u_lmad");
            g->t_acc = gl->GetUniformLocation(g->tprog, "u_acc"); g->t_tk = gl->GetUniformLocation(g->tprog, "u_tk");
            gl->Uniform2f(g->t_scr, (float)w, (float)h);
            gl->Uniform1i(g->t_tex, 0);
            gl->UseProgram(g->prog);
        }
    }
    {   /* [fxpic] OP_MESH: any failure only means the big pictures stay empty (logged) */
        char merr[300] = "";
        unsigned mvs = compile(gl, GLV_VERTEX_SHADER, VS_MESH, merr, sizeof merr), mfs = mvs ? compile(gl, GLV_FRAGMENT_SHADER, FS_MESH, merr, sizeof merr) : 0;
        int mok = 0;
        if (mvs && mfs) {
            g->mprog = gl->CreateProgram();
            gl->AttachShader(g->mprog, mvs); gl->AttachShader(g->mprog, mfs);
            gl->BindAttribLocation(g->mprog, 0, "a_pos"); gl->BindAttribLocation(g->mprog, 1, "a_col");
            gl->LinkProgram(g->mprog);
            gl->GetProgramiv(g->mprog, GLV_LINK_STATUS, &mok);
        }
        if (mvs) gl->DeleteShader(mvs);
        if (mfs) gl->DeleteShader(mfs);
        if (!mok) {
            fprintf(stderr, "[sp16-mod] gpu: mesh program not usable (%s)\n", merr[0] ? merr : "link failed");
            if (g->mprog) gl->DeleteProgram(g->mprog);
            g->mprog = 0;
        } else {
            gl->UseProgram(g->mprog);
            g->m_flip = gl->GetUniformLocation(g->mprog, "u_flip");
            g->m_scr = gl->GetUniformLocation(g->mprog, "u_scr");
            gl->Uniform2f(g->m_scr, (float)w, (float)h);
            gl->UseProgram(g->prog);
            gl->GenBuffers(3, g->mvbo); gl->GenBuffers(3, g->mibo);
        }
    }
    gl->Disable(GLV_DITHER);                                   /* the unit's surface is RGB565: no dithering */
    gl->Disable(GLV_DEPTH_TEST);
    gl->Disable(GLV_CULL_FACE);
    gl->Enable(GLV_BLEND);
    gl->BlendFunc(GLV_SRC_ALPHA, GLV_ONE_MINUS_SRC_ALPHA);
    gl->PixelStorei(GLV_UNPACK_ALIGNMENT, 1);
    gl->PixelStorei(GLV_PACK_ALIGNMENT, 1);
#if SP16_GPU_GBM
    gl->GenBuffers(3, g->vring); gl->GenBuffers(1, &g->ibo); gl->GenBuffers(3, g->cring);
    g->vbo = g->vring[0]; g->cvbo = g->cring[0]; g->ring = 0;
    g->nring = getenv("SP16_GPU_RING") && getenv("SP16_GPU_RING")[0] == '0' ? 1 : 3;   /* 0 = one buffer (A/B test) */
#else
    gl->GenBuffers(1, &g->vbo); gl->GenBuffers(1, &g->ibo); gl->GenBuffers(1, &g->cvbo);
#endif
    idx = malloc(sizeof *idx * 6 * MAX_QUADS_PER_DRAW);
    if (!idx) { snprintf(err, (size_t)errn, "out of memory"); return -1; }
    for (i = 0; i < MAX_QUADS_PER_DRAW; i++) {
        const unsigned short b = (unsigned short)(i * 4);
        idx[6 * i] = b; idx[6 * i + 1] = (unsigned short)(b + 1); idx[6 * i + 2] = (unsigned short)(b + 2);
        idx[6 * i + 3] = (unsigned short)(b + 1); idx[6 * i + 4] = (unsigned short)(b + 3); idx[6 * i + 5] = (unsigned short)(b + 2);
    }
    gl->BindBuffer(GLV_ELEMENT_ARRAY_BUFFER, g->ibo);
    gl->BufferData(GLV_ELEMENT_ARRAY_BUFFER, (long)(sizeof *idx * 6 * MAX_QUADS_PER_DRAW), idx, GLV_STATIC_DRAW);
    free(idx);
    for (i = 0; i < 6; i++) gl->EnableVertexAttribArray((unsigned)i);
    g->fbo_on = 0;
    if (want_fbo) {                                            /* the kept frame: RGBA8 texture of the screen size */
        gl->GenTextures(1, &g->fbotex);
        gl->BindTexture(GLV_TEXTURE_2D, g->fbotex);
        gl->TexParameteri(GLV_TEXTURE_2D, GLV_TEXTURE_MIN_FILTER, GLV_NEAREST);
        gl->TexParameteri(GLV_TEXTURE_2D, GLV_TEXTURE_MAG_FILTER, GLV_NEAREST);
        gl->TexParameteri(GLV_TEXTURE_2D, GLV_TEXTURE_WRAP_S, GLV_CLAMP_TO_EDGE);
        gl->TexParameteri(GLV_TEXTURE_2D, GLV_TEXTURE_WRAP_T, GLV_CLAMP_TO_EDGE);
        gl->TexImage2D(GLV_TEXTURE_2D, 0, GLV_RGBA, w, h, 0, GLV_RGBA, GLV_UNSIGNED_BYTE, NULL);
        gl->GenFramebuffers(1, &g->fbo);
        gl->BindFramebuffer(GLV_FRAMEBUFFER, g->fbo);
        gl->FramebufferTexture2D(GLV_FRAMEBUFFER, GLV_COLOR_ATTACHMENT0, GLV_TEXTURE_2D, g->fbotex, 0);
        if (gl->CheckFramebufferStatus(GLV_FRAMEBUFFER) == GLV_FRAMEBUFFER_COMPLETE) {
            g->fbo_on = 1;
            gl->Viewport(0, 0, w, h);
            gl->ClearColor(0, 0, 0, 1);
            gl->Clear(GLV_COLOR_BUFFER_BIT);
        } else {
            gl->BindFramebuffer(GLV_FRAMEBUFFER, 0);
            gl->DeleteFramebuffers(1, &g->fbo); gl->DeleteTextures(1, &g->fbotex);
            g->fbo = g->fbotex = 0;
        }
        gl->BindFramebuffer(GLV_FRAMEBUFFER, 0);
    }
    caps->fbo = g->fbo_on;
    {
        const unsigned e = gl->GetError();
        if (e != GLV_NO_ERROR) { snprintf(err, (size_t)errn, "GL error 0x%x during set-up", e); return -1; }
    }
    return 0;
}

static void attribs(const gl_api_t *gl, size_t base_quad)
{
    const int stride = FLOATS_PER_VERT * 4;
    const char *b = (const char *)(base_quad * VERTS_PER_QUAD * (size_t)stride);
    gl->VertexAttribPointer(0, 2, GLV_FLOAT, 0, stride, b);
    gl->VertexAttribPointer(1, 2, GLV_FLOAT, 0, stride, b + 8);
    gl->VertexAttribPointer(2, 4, GLV_FLOAT, 0, stride, b + 16);
    gl->VertexAttribPointer(3, 4, GLV_FLOAT, 0, stride, b + 32);
    gl->VertexAttribPointer(4, 4, GLV_FLOAT, 0, stride, b + 48);
    gl->VertexAttribPointer(5, 4, GLV_FLOAT, 0, stride, b + 64);
}

static void bind_page(gles_t *g, int page)
{
    const gl_api_t *gl = g->gl;
    if (page < 0 || page >= g->ntex) page = 0;
    gl->BindTexture(GLV_TEXTURE_2D, g->ntex ? g->tex[page] : 0);
    if (g->ntex) gl->Uniform2f(g->u_inv, 1.0f / (float)g->tdim[page].w, 1.0f / (float)g->tdim[page].h);
}

/* [fxpic] one mesh with its own small program; afterwards the quads' program and buffers are bound again */
static void draw_mesh(gles_t *g, const batch_t *b)
{
    const gl_api_t *gl = g->gl;
    const char *v = (const char *)((size_t)b->vfirst * sizeof(mesh_vtx_t));
    int i;
    if (!g->mprog) return;
    gl->UseProgram(g->mprog);
    gl->Uniform1f(g->m_flip, g->flip);
    gl->BindBuffer(GLV_ARRAY_BUFFER, g->mvbo[g->mring]);
    gl->BindBuffer(GLV_ELEMENT_ARRAY_BUFFER, g->mibo[g->mring]);
    gl->VertexAttribPointer(0, 2, GLV_FLOAT, 0, (int)sizeof(mesh_vtx_t), v);
    gl->VertexAttribPointer(1, 4, GLV_UNSIGNED_BYTE, 1, (int)sizeof(mesh_vtx_t), v + 8);
    for (i = 2; i < 6; i++) gl->VertexAttribPointer((unsigned)i, 2, GLV_FLOAT, 0, (int)sizeof(mesh_vtx_t), v);   /* enabled but unused: inside this buffer */
    if (b->no > 0) {
        gl->Disable(GLV_BLEND);
        gl->DrawElements(GLV_TRIANGLES, b->no, GLV_UNSIGNED_SHORT, (const void *)((size_t)b->first * sizeof(uint16_t)));
        gl->Enable(GLV_BLEND);
    }
    if (b->n > b->no) gl->DrawElements(GLV_TRIANGLES, b->n - b->no, GLV_UNSIGNED_SHORT, (const void *)((size_t)(b->first + b->no) * sizeof(uint16_t)));
    gl->UseProgram(g->prog);
    gl->BindBuffer(GLV_ARRAY_BUFFER, g->vbo);
    gl->BindBuffer(GLV_ELEMENT_ARRAY_BUFFER, g->ibo);
}

static void draw_batches(gles_t *g, const gles_frame_t *f, const rect_t *r)      /* r: the scissor box (NULL = all) */
{
    const gl_api_t *gl = g->gl;
    int i, i0 = 0;
    if (r)                                                                       /* [fxpic] a mesh covers its box: what lies under it here is not drawn */
        for (i = f->nb - 1; i > 0; i--) {
            const batch_t *b = &f->b[i];
            if (b->mesh && b->x0 <= (float)r->x0 && b->y0 <= (float)r->y0 && b->x1 >= (float)r->x1 && b->y1 >= (float)r->y1) { i0 = i; break; }
        }
    for (i = i0; i < f->nb; i++) {
        const batch_t *b = &f->b[i];
        if (r && (b->x1 <= (float)r->x0 || b->x0 >= (float)r->x1 || b->y1 <= (float)r->y0 || b->y0 >= (float)r->y1)) continue;   /* [optui] nothing of it here */
#if SP16_GPU_GBM
        g->prof.draws++;
#endif
        if (b->mesh) { draw_mesh(g, b); continue; }
        bind_page(g, f->b[i].page);
        attribs(gl, (size_t)f->b[i].first);
        gl->DrawElements(GLV_TRIANGLES, f->b[i].n * 6, GLV_UNSIGNED_SHORT, 0);
    }
}

#if !SP16_GPU_GBM
/* the window copy: one quad of the kept frame over r (screen coords), blending off */
static void copy_rect(gles_t *g, rect_t r, int mode)
{
    const gl_api_t *gl = g->gl;
    float v[4 * FLOATS_PER_VERT];
    int k;
    memset(v, 0, sizeof v);
    for (k = 0; k < 4; k++) {
        float *o = v + k * FLOATS_PER_VERT;
        o[0] = o[2] = (float)((k & 1) ? r.x1 : r.x0);
        o[1] = o[3] = (float)((k & 2) ? r.y1 : r.y0);
        o[6] = (float)g->w; o[7] = (float)g->h;
        o[8] = o[9] = o[10] = 255; o[11] = 100; o[15] = (float)mode;
    }
    gl->BindBuffer(GLV_ARRAY_BUFFER, g->cvbo);
    gl->BufferData(GLV_ARRAY_BUFFER, (long)sizeof v, v, GLV_STREAM_DRAW);
    attribs(gl, 0);
    gl->DrawElements(GLV_TRIANGLES, 6, GLV_UNSIGNED_SHORT, 0);
}
#endif

#if SP16_GPU_GBM
/* [gpu612] a vertex upload into the bound GL_ARRAY_BUFFER, whose allocated size is *cap: the buffer is (re)allocated
 * only when it is too small (powers of two from 16 KB), then written with glBufferSubData. A glBufferData of another
 * size than the last one makes Mesa drop the buffer and create a new one: a new GEM object every frame (alloc, page
 * faults on its first writes, free), because the frame's vertex count changes. Without glBufferSubData: as before. */
static int getenv_vbo_old(void)              /* SP16_GPU_VBO=old: glBufferData per upload (A/B test) */
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("SP16_GPU_VBO"); v = e && strcmp(e, "old") == 0; }
#if SP16_APROF
    {   /* profiling builds: the file /tmp/sp16_vbo_old switches it live (looked at once a second) */
        static time_t t0;
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC_COARSE, &ts);
        if (ts.tv_sec != t0) { t0 = ts.tv_sec; v = access("/tmp/sp16_vbo_old", F_OK) == 0; }
    }
#endif
    return v;
}
static void vbo_put(gles_t *g, long *cap, long size, const void *data)
{
    const gl_api_t *gl = g->gl;
    if (!gl->BufferSubData || getenv_vbo_old()) { gl->BufferData(GLV_ARRAY_BUFFER, size, data, GLV_STREAM_DRAW); *cap = 0; return; }
    if (size > *cap) {
        long c = 16384;
        while (c < size) c *= 2;
        gl->BufferData(GLV_ARRAY_BUFFER, c, NULL, GLV_DYNAMIC_DRAW);
        *cap = c;
    }
    gl->BufferSubData(GLV_ARRAY_BUFFER, 0, size, data);
}

/* [gpu612] every window copy of a frame in one buffer upload, then one draw per box (its own scissor), the same quads
 * as copy_rect. Mesa etnaviv: a glBufferData of the same size on a buffer the GPU still reads waits for the GPU (and
 * flushes the batch first when the buffer is in it), so one upload per copy box cost a flush + wait per box. */
static void copy_rects(gles_t *g, const rect_t *rs, int n, int mode)
{
    const gl_api_t *gl = g->gl;
    float v[(HIST + 1) * 4 * FLOATS_PER_VERT];
    int i, k;
    if (n > HIST + 1) n = HIST + 1;
    memset(v, 0, sizeof v);
    for (i = 0; i < n; i++)
        for (k = 0; k < 4; k++) {
            float *o = v + (i * 4 + k) * FLOATS_PER_VERT;
            o[0] = o[2] = (float)((k & 1) ? rs[i].x1 : rs[i].x0);
            o[1] = o[3] = (float)((k & 2) ? rs[i].y1 : rs[i].y0);
            o[6] = (float)g->w; o[7] = (float)g->h;
            o[8] = o[9] = o[10] = 255; o[11] = 100; o[15] = (float)mode;
        }
    gl->BindBuffer(GLV_ARRAY_BUFFER, g->cvbo);
    vbo_put(g, &g->ccap[g->ring], (long)((size_t)n * 4 * FLOATS_PER_VERT * sizeof(float)), v);
    for (i = 0; i < n; i++) {
        const rect_t r = rs[i];
        gl->Scissor(r.x0, g->h - r.y1, r.x1 - r.x0, r.y1 - r.y0);
        attribs(gl, (size_t)i);
        gl->DrawElements(GLV_TRIANGLES, 6, GLV_UNSIGNED_SHORT, 0);
        g->prof.copy_px += (long)(r.x1 - r.x0) * (r.y1 - r.y0);
    }
}
#endif

static rect_t bbox(const gles_frame_t *f, int w, int h)
{
    rect_t u;
    int i;
    if (f->nrect == 0) { u.x0 = 0; u.y0 = 0; u.x1 = w; u.y1 = h; return u; }
    u = f->rect[0];
    for (i = 1; i < f->nrect; i++) {
        if (f->rect[i].x0 < u.x0) u.x0 = f->rect[i].x0;
        if (f->rect[i].y0 < u.y0) u.y0 = f->rect[i].y0;
        if (f->rect[i].x1 > u.x1) u.x1 = f->rect[i].x1;
        if (f->rect[i].y1 > u.y1) u.y1 = f->rect[i].y1;
    }
    return u;
}

/* [plaits-screen] this frame's changed area: one box as before, or its rectangles when they cover at most 70 % of it */
static boxes_t changed(const gles_frame_t *f, int w, int h)
{
    boxes_t b;
    long sum = 0;
    int i;
    b.r[0] = bbox(f, w, h); b.n = 1;
    if (f->nrect < 2 || f->nrect > BOXES) return b;
    for (i = 0; i < f->nrect; i++) sum += (long)(f->rect[i].x1 - f->rect[i].x0) * (f->rect[i].y1 - f->rect[i].y0);
    if (sum * 10 > (long)(b.r[0].x1 - b.r[0].x0) * (b.r[0].y1 - b.r[0].y0) * 7) return b;
    for (i = 0; i < f->nrect; i++) b.r[i] = f->rect[i];
    b.n = f->nrect;
    return b;
}

/* [smooth] r into the list of boxes to copy. The window's 2nd and 3rd buffer have missed the frames before this one, mostly with
 * the same box or one that overlaps: what is copied is the finished kept frame, so an area belongs in the list once. A box
 * inside another goes, and two boxes become their bounding box where that is no larger than the two together. (XY at 40 Hz:
 * 818000 px a frame, 2.7 times its box; the GPU then took 19 ms a frame and the page fell to 19 frames/s.) */
static int add_box(rect_t *cp, int n, rect_t r)
{
    int m;
    for (m = 0; m < n; ) {
        const rect_t c = cp[m];
        rect_t u;
        if (r.x0 >= c.x0 && r.y0 >= c.y0 && r.x1 <= c.x1 && r.y1 <= c.y1) return n;
        u.x0 = r.x0 < c.x0 ? r.x0 : c.x0; u.y0 = r.y0 < c.y0 ? r.y0 : c.y0;
        u.x1 = r.x1 > c.x1 ? r.x1 : c.x1; u.y1 = r.y1 > c.y1 ? r.y1 : c.y1;
        if ((long)(u.x1 - u.x0) * (u.y1 - u.y0) <= (long)(r.x1 - r.x0) * (r.y1 - r.y0) + (long)(c.x1 - c.x0) * (c.y1 - c.y0)) {
            r = u; cp[m] = cp[--n]; m = 0;                              /* grown: look at the others again */
        } else m++;
    }
    cp[n++] = r;
    return n;
}

/* [plaits-screen] several boxes to the window: one buffer, one draw (the quads are exact, the scissor is their box) */
static void copy_many(gles_t *g, const rect_t *rs, int n, int mode)
{
    const gl_api_t *gl = g->gl;
    static float v[(HIST + 1) * BOXES * 4 * FLOATS_PER_VERT];           /* the GL thread only */
    rect_t u = rs[0];
    int i, k;
    memset(v, 0, (size_t)n * 4 * FLOATS_PER_VERT * sizeof *v);
    for (i = 0; i < n; i++) {
        const rect_t r = rs[i];
        if (r.x0 < u.x0) u.x0 = r.x0;
        if (r.y0 < u.y0) u.y0 = r.y0;
        if (r.x1 > u.x1) u.x1 = r.x1;
        if (r.y1 > u.y1) u.y1 = r.y1;
        for (k = 0; k < 4; k++) {
            float *o = v + (i * 4 + k) * FLOATS_PER_VERT;
            o[0] = o[2] = (float)((k & 1) ? r.x1 : r.x0);
            o[1] = o[3] = (float)((k & 2) ? r.y1 : r.y0);
            o[6] = (float)g->w; o[7] = (float)g->h;
            o[8] = o[9] = o[10] = 255; o[11] = 100; o[15] = (float)mode;
        }
#if SP16_GPU_GBM
        g->prof.copy_px += (long)(r.x1 - r.x0) * (r.y1 - r.y0);
#endif
    }
    gl->BindBuffer(GLV_ARRAY_BUFFER, g->cvbo);
#if SP16_GPU_GBM
    vbo_put(g, &g->ccap[g->ring], (long)((size_t)n * 4 * FLOATS_PER_VERT * sizeof(float)), v);
#else
    gl->BufferData(GLV_ARRAY_BUFFER, (long)((size_t)n * 4 * FLOATS_PER_VERT * sizeof(float)), v, GLV_STREAM_DRAW);
#endif
    gl->Scissor(u.x0, g->h - u.y1, u.x1 - u.x0, u.y1 - u.y0);
    attribs(gl, 0);
    gl->DrawElements(GLV_TRIANGLES, n * 6, GLV_UNSIGNED_SHORT, 0);
}

/* [picture] the copy to the window when a theme is on and a box keeps its own colours: rectangles inside the box go through
 * the plain program only, the others through the theme and, where they meet the box, plainly over it. One buffer, two draws */
static void copy_split(gles_t *g, const rect_t *rs, int n, rect_t raw)
{
    const gl_api_t *gl = g->gl;
    enum { MAXC = (HIST + 1) * BOXES };
    static float v[2 * MAXC * 4 * FLOATS_PER_VERT];                     /* the GL thread only */
    rect_t q[2 * MAXC];
    int i, k, nt = 0, nr = 0, part;
    if (n > MAXC) n = MAXC;
    for (i = 0; i < n; i++)
        if (!(rs[i].x0 >= raw.x0 && rs[i].y0 >= raw.y0 && rs[i].x1 <= raw.x1 && rs[i].y1 <= raw.y1)) q[nt++] = rs[i];
    for (i = 0; i < n; i++) {
        rect_t r = rs[i];
        if (r.x0 < raw.x0) r.x0 = raw.x0;
        if (r.y0 < raw.y0) r.y0 = raw.y0;
        if (r.x1 > raw.x1) r.x1 = raw.x1;
        if (r.y1 > raw.y1) r.y1 = raw.y1;
        if (r.x0 < r.x1 && r.y0 < r.y1) q[nt + nr++] = r;
    }
    if (nt + nr == 0) return;
    memset(v, 0, (size_t)(nt + nr) * 4 * FLOATS_PER_VERT * sizeof *v);
    for (i = 0; i < nt + nr; i++) {
        for (k = 0; k < 4; k++) {
            float *o = v + (i * 4 + k) * FLOATS_PER_VERT;
            o[0] = o[2] = (float)((k & 1) ? q[i].x1 : q[i].x0);
            o[1] = o[3] = (float)((k & 2) ? q[i].y1 : q[i].y0);
            o[6] = (float)g->w; o[7] = (float)g->h;
            o[8] = o[9] = o[10] = 255; o[11] = 100.01f; o[15] = (float)M_PIC;
        }
#if SP16_GPU_GBM
        g->prof.copy_px += (long)(q[i].x1 - q[i].x0) * (q[i].y1 - q[i].y0);
#endif
    }
    gl->BindBuffer(GLV_ARRAY_BUFFER, g->cvbo);
#if SP16_GPU_GBM
    vbo_put(g, &g->ccap[g->ring], (long)((size_t)(nt + nr) * 4 * FLOATS_PER_VERT * sizeof(float)), v);
#else
    gl->BufferData(GLV_ARRAY_BUFFER, (long)((size_t)(nt + nr) * 4 * FLOATS_PER_VERT * sizeof(float)), v, GLV_STREAM_DRAW);
#endif
    for (part = 0; part < 2; part++) {
        const int first = part ? nt : 0, m = part ? nr : nt;
        rect_t u;
        if (part) gl->UseProgram(g->prog);
        if (m == 0) continue;
        u = q[first];
        for (i = first + 1; i < first + m; i++) {
            if (q[i].x0 < u.x0) u.x0 = q[i].x0;
            if (q[i].y0 < u.y0) u.y0 = q[i].y0;
            if (q[i].x1 > u.x1) u.x1 = q[i].x1;
            if (q[i].y1 > u.y1) u.y1 = q[i].y1;
        }
        gl->Scissor(u.x0, g->h - u.y1, u.x1 - u.x0, u.y1 - u.y0);
        attribs(gl, (size_t)first);
        gl->DrawElements(GLV_TRIANGLES, m * 6, GLV_UNSIGNED_SHORT, 0);
    }
}

#if SP16_GPU_GBM
/* [optui] Mesa etnaviv's temporary for an upload into a big texture (see page_t) stays in its buffer cache while it was used in
 * the last second or so: an upload of four blank texels keeps it warm (BIG_WARM_MS), so a glyph seen for the first time after a
 * quiet minute costs no 100 ms allocation. And only one such temporary: a second upload while the GPU still works on the
 * first would allocate another, so the GPU finishes first (the upload itself would wait for it anyway). */
#define BIG_TEX (512L * 1024)
#define BIG_WARM_MS 900.0
static void big_upload(gles_t *g, double now)
{
    if (now - g->big_at < 100.0) g->gl->Finish();
    g->big_at = now;
}
static void keep_warm(gles_t *g, const gles_frame_t *f, double now)
{
    static const uint8_t blank[16 * KEEP_H * 4];
    int i;
    if (g->ntex == 0 || (long)g->tdim[0].w * g->tdim[0].h < BIG_TEX || now - g->big_at < BIG_WARM_MS || f->keep_y < 0) return;
    for (i = 0; i < f->nup; i++) if (f->up[i].page == 0) return;       /* one goes there anyway */
    big_upload(g, now);
    g->gl->BindTexture(GLV_TEXTURE_2D, g->tex[0]);
    g->gl->TexSubImage2D(GLV_TEXTURE_2D, 0, 0, f->keep_y, 16, KEEP_H, GLV_RGBA, GLV_UNSIGNED_BYTE, blank);
}
#endif

int gles_gl_draw(gles_t *g, gles_frame_t *f, int buffer_age)
{
    const gl_api_t *gl = g->gl;
    int i;
    unsigned e;
#if SP16_GPU_GBM
    double pt0 = prof_ms(), pt1 = pt0, pt2 = pt0, pt3 = pt0;
#endif
#if SP16_GPU_GBM
    const int newfrom = g->ntex;            /* [gpu612] pages created by this frame: uploaded whole, see below */
#endif
    /* new atlas pages, then this frame's uploads */
    if (f->npages > g->ntex) {
        if (grow((void **)&g->tex, &g->captex, f->npages, sizeof(unsigned)) || grow((void **)&g->tdim, &g->captdim, f->npages, sizeof(dim_t))) return GLV_OUT_OF_MEMORY;
        for (i = g->ntex; i < f->npages; i++) {
            gl->GenTextures(1, &g->tex[i]);
            gl->BindTexture(GLV_TEXTURE_2D, g->tex[i]);
            gl->TexParameteri(GLV_TEXTURE_2D, GLV_TEXTURE_MIN_FILTER, GLV_NEAREST);
            gl->TexParameteri(GLV_TEXTURE_2D, GLV_TEXTURE_MAG_FILTER, GLV_NEAREST);
            gl->TexParameteri(GLV_TEXTURE_2D, GLV_TEXTURE_WRAP_S, GLV_CLAMP_TO_EDGE);
            gl->TexParameteri(GLV_TEXTURE_2D, GLV_TEXTURE_WRAP_T, GLV_CLAMP_TO_EDGE);
            g->tdim[i].w = g->tdim[i].h = 0;                    /* its size: below */
        }
        g->ntex = f->npages;
    }
    for (i = 0; i < f->npages; i++)                             /* [optui] a new texture, or one of its own whose picture changed size */
        if (g->tdim[i].w != f->dim[i].w || g->tdim[i].h != f->dim[i].h) {
            gl->BindTexture(GLV_TEXTURE_2D, g->tex[i]);
            gl->TexImage2D(GLV_TEXTURE_2D, 0, GLV_RGBA, f->dim[i].w, f->dim[i].h, 0, GLV_RGBA, GLV_UNSIGNED_BYTE, NULL);
            g->tdim[i] = f->dim[i];
        }
#if SP16_GPU_GBM
    /* [gpu612] a page new in this frame (the start-up atlas: ~1900 pictures): its pictures put together in memory
     * and the rows they cover uploaded in one glTexSubImage2D. Mesa etnaviv maps, tiles on the CPU and unmaps per
     * call: 1900 small calls took ~1.1 s. Texels no picture covers (the gutters) become 0 - a new page's texels
     * were undefined before. Pages that already hold pictures keep the per-picture uploads. */
    for (int pg = newfrom; pg < g->ntex; pg++) {
        const int W = g->tdim[pg].w;
        int y0 = g->tdim[pg].h, y1 = 0, nhit = 0;
        uint8_t *buf;
        for (i = 0; i < f->nup; i++)
            if (f->up[i].page == pg) { const upload_t *u = &f->up[i]; if (u->y < y0) y0 = u->y; if (u->y + u->h > y1) y1 = u->y + u->h; nhit++; }
        if (nhit < 2) continue;
        buf = calloc((size_t)W * (size_t)(y1 - y0), 4);
        if (!buf) continue;                                     /* no memory: the per-picture uploads below */
        for (i = 0; i < f->nup; i++) {
            const upload_t *u = &f->up[i];
            int r;
            if (u->page != pg) continue;
            for (r = 0; r < u->h; r++)
                memcpy(buf + ((size_t)(u->y - y0 + r) * W + u->x) * 4, f->stage + u->off + (size_t)r * u->w * 4, (size_t)u->w * 4);
        }
        gl->BindTexture(GLV_TEXTURE_2D, g->tex[pg]);
        gl->TexSubImage2D(GLV_TEXTURE_2D, 0, 0, y0, W, y1 - y0, GLV_RGBA, GLV_UNSIGNED_BYTE, buf);
        free(buf);
        for (i = 0; i < f->nup; i++) if (f->up[i].page == pg) f->up[i].page = -1 - pg;   /* done (marked) */
    }
#endif
#if SP16_GPU_GBM
    keep_warm(g, f, prof_ms());
#endif
    for (i = 0; i < f->nup; i++) {
        const upload_t *u = &f->up[i];
#if SP16_GPU_GBM
        if (u->page < 0) continue;
        if ((long)g->tdim[u->page].w * g->tdim[u->page].h >= BIG_TEX && (u->w < g->tdim[u->page].w || u->h < g->tdim[u->page].h)) big_upload(g, prof_ms());
#endif
        gl->BindTexture(GLV_TEXTURE_2D, g->tex[u->page]);
        gl->TexSubImage2D(GLV_TEXTURE_2D, 0, u->x, u->y, u->w, u->h, GLV_RGBA, GLV_UNSIGNED_BYTE, f->stage + u->off);
    }
#if SP16_GPU_GBM
    pt1 = prof_ms();
#endif
    if (f->nrect < 0 || (f->nq == 0 && f->nmi == 0)) {                          /* uploads only */
#if SP16_GPU_GBM
        g->prof.upload_ms += pt1 - pt0;
#endif
        e = gl->GetError();
        return e == GLV_NO_ERROR ? 0 : (int)e;
    }
#if SP16_GPU_GBM
    /* [gpu612] a buffer the GPU is done with: the one of three frames ago (Mesa etnaviv waits for the GPU on a
     * glBufferData into a buffer it still reads, see copy_rects) */
    g->ring = (g->ring + 1) % g->nring;
    g->vbo = g->vring[g->ring]; g->cvbo = g->cring[g->ring];
#endif
    gl->BindBuffer(GLV_ARRAY_BUFFER, g->vbo);
#if SP16_GPU_GBM
    vbo_put(g, &g->vcap[g->ring], (long)((size_t)f->nq * VERTS_PER_QUAD * FLOATS_PER_VERT * 4), f->v);
#else
    gl->BufferData(GLV_ARRAY_BUFFER, (long)((size_t)f->nq * VERTS_PER_QUAD * FLOATS_PER_VERT * 4), f->v, GLV_STREAM_DRAW);
#endif
    if (f->nmi && g->mprog) {                                  /* [fxpic] small (a picture: < 50 KB), a buffer the GPU is done with */
        g->mring = (g->mring + 1) % 3;
        gl->BindBuffer(GLV_ARRAY_BUFFER, g->mvbo[g->mring]);
        gl->BufferData(GLV_ARRAY_BUFFER, (long)((size_t)f->nmv * sizeof *f->mv), f->mv, GLV_STREAM_DRAW);
        gl->BindBuffer(GLV_ELEMENT_ARRAY_BUFFER, g->mibo[g->mring]);
        gl->BufferData(GLV_ELEMENT_ARRAY_BUFFER, (long)((size_t)f->nmi * sizeof *f->mi), f->mi, GLV_STREAM_DRAW);
        gl->BindBuffer(GLV_ARRAY_BUFFER, g->vbo);
    }
    gl->BindBuffer(GLV_ELEMENT_ARRAY_BUFFER, g->ibo);
#if SP16_GPU_GBM
    pt2 = prof_ms();
#endif
    if (g->fbo_on) {
        boxes_t cur;
        rect_t cp[(HIST + 1) * BOXES];
        int ncp = 0, many, k;
        gl->BindFramebuffer(GLV_FRAMEBUFFER, g->fbo);
        gl->Viewport(0, 0, g->w, g->h);
        g->flip = 1.0f;
        gl->Uniform1f(g->u_flip, 1.0f);                        /* kept frame: GL row r = screen row r */
        gl->Enable(GLV_SCISSOR_TEST);
        gl->Enable(GLV_BLEND);
        if (f->nrect == 0) { gl->Scissor(0, 0, g->w, g->h); draw_batches(g, f, NULL); }
        else for (i = 0; i < f->nrect; i++) {
            const rect_t r = f->rect[i];
            gl->Scissor(r.x0, r.y0, r.x1 - r.x0, r.y1 - r.y0);
            draw_batches(g, f, &r);
        }
#if SP16_GPU_GBM
        pt3 = prof_ms();
#endif
        /* to the window: this frame's box, plus the boxes of the frames the buffer has missed */
        cur = changed(f, g->w, g->h);
        many = cur.n > 1;
        for (k = 0; k < cur.n; k++) ncp = add_box(cp, ncp, cur.r[k]);
        if (buffer_age >= 1 && buffer_age - 1 <= g->nhist)
            for (i = 0; i < buffer_age - 1; i++) {
                many |= g->hist[i].n > 1;
                for (k = 0; k < g->hist[i].n; k++) ncp = add_box(cp, ncp, g->hist[i].r[k]);
            }
        else { many = 0; cp[0].x0 = 0; cp[0].y0 = 0; cp[0].x1 = g->w; cp[0].y1 = g->h; ncp = 1; }
        for (i = 0, g->copied = 0; i < ncp; i++) g->copied += (long)(cp[i].x1 - cp[i].x0) * (cp[i].y1 - cp[i].y0);
        for (i = HIST - 1; i > 0; i--) g->hist[i] = g->hist[i - 1];
        g->hist[0] = cur;
        if (g->nhist < HIST) g->nhist++;
        gl->BindFramebuffer(GLV_FRAMEBUFFER, g->winfbo);
        if (g->no_window) { gl->Disable(GLV_SCISSOR_TEST); e = gl->GetError(); return e == GLV_NO_ERROR ? 0 : (int)e; }
        gl->Viewport(0, 0, g->w, g->h);
        gl->Uniform1f(g->u_flip, -1.0f);
        gl->Disable(GLV_BLEND);
        gl->BindTexture(GLV_TEXTURE_2D, g->fbotex);
        gl->Uniform2f(g->u_inv, 1.0f / (float)g->w, 1.0f / (float)g->h);
        {   /* [theme] the copy to the window is where a theme recolours the finished frame (STOCK: the plain copy,
             * main program, as before) */
            const int th = theme_get();
            const int themed = theme_frame_pass(th) && g->tprog && gl->Uniform3f && gl->Uniform4f;
            if (themed) {
                const theme_params_t *p = theme_params(th);
                gl->UseProgram(g->tprog);
                gl->Uniform1f(g->t_flip, -1.0f);
                gl->Uniform2f(g->t_inv, 1.0f / (float)g->w, 1.0f / (float)g->h);
                gl->Uniform3f(g->t_ramp, p->ramp[0], p->ramp[1], p->ramp[2]);
                gl->Uniform3f(g->t_lmad, p->low, p->mul, p->add);
                gl->Uniform3f(g->t_acc, p->acc[0], p->acc[1], p->acc[2]);
                gl->Uniform4f(g->t_tk, p->lift, p->gain, p->keep, p->dim);
            }
            if (themed && f->raw.x1 > f->raw.x0) copy_split(g, cp, ncp, f->raw);          /* [picture] */
            else if (many) copy_many(g, cp, ncp, M_PIC);
#if SP16_GPU_GBM
            else copy_rects(g, cp, ncp, M_PIC);
#else
            else for (i = 0; i < ncp; i++) {
                const rect_t r = cp[i];
                gl->Scissor(r.x0, g->h - r.y1, r.x1 - r.x0, r.y1 - r.y0);
                copy_rect(g, r, M_PIC);
            }
#endif
            if (themed) gl->UseProgram(g->prog);
        }
        gl->Enable(GLV_BLEND);
        gl->Disable(GLV_SCISSOR_TEST);
    } else {                                                   /* no kept frame: the whole frame into the window */
        if (theme_frame_pass(theme_get()) && !g->warned_theme) {   /* [theme] only the kept-frame copy recolours */
            fprintf(stderr, "[sp16-mod] gpu: no kept frame, theme %s not shown\n", theme_name(theme_get()));
            g->warned_theme = 1;
        }
        gl->BindFramebuffer(GLV_FRAMEBUFFER, g->winfbo);
        gl->Viewport(0, 0, g->w, g->h);
        g->flip = -1.0f;
        gl->Uniform1f(g->u_flip, -1.0f);
        gl->Disable(GLV_SCISSOR_TEST);
        gl->Enable(GLV_BLEND);
        draw_batches(g, f, NULL);
    }
#if SP16_GPU_GBM
    {
        double pt4 = prof_ms(), pt5;
        if (g->prof_finish) gl->Finish();
        pt5 = prof_ms();
        g->prof.frames++; g->prof.quads += f->nq; g->prof.batches += f->nb; g->prof.rects += f->nrect;
        g->prof.upload_ms += pt1 - pt0; g->prof.vbo_ms += pt2 - pt1; g->prof.fbo_ms += pt3 - pt2;
        g->prof.copy_ms += pt4 - pt3; g->prof.finish_ms += pt5 - pt4;
    }
#endif
    e = gl->GetError();
    return e == GLV_NO_ERROR ? 0 : (int)e;
}

#if SP16_GPU_GBM
void gles_glprof_take(gles_t *g, gles_glprof_t *out) { *out = g->prof; memset(&g->prof, 0, sizeof g->prof); }
#endif

long gles_copied(const gles_t *g) { return g->copied; }

int gles_gl_readback(gles_t *g, uint32_t *rgb)
{
    const gl_api_t *gl = g->gl;
    uint8_t *b;
    int i;
    if (!g->fbo_on) return -1;
    b = malloc((size_t)g->w * g->h * 4);
    if (!b) return -1;
    gl->BindFramebuffer(GLV_FRAMEBUFFER, g->fbo);
    gl->ReadPixels(0, 0, g->w, g->h, GLV_RGBA, GLV_UNSIGNED_BYTE, b);
    gl->BindFramebuffer(GLV_FRAMEBUFFER, 0);
    for (i = 0; i < g->w * g->h; i++) rgb[i] = (uint32_t)b[4 * i] << 16 | (uint32_t)b[4 * i + 1] << 8 | b[4 * i + 2];
    free(b);
    return gl->GetError() == GLV_NO_ERROR ? 0 : -1;
}

void gles_gl_release(gles_t *g)
{
    const gl_api_t *gl = g->gl;
    if (!gl) return;
    if (g->ntex) gl->DeleteTextures(g->ntex, g->tex);
    g->ntex = 0;
    if (g->fbo) gl->DeleteFramebuffers(1, &g->fbo);
    if (g->fbotex) gl->DeleteTextures(1, &g->fbotex);
#if SP16_GPU_GBM
    if (g->vring[0]) { gl->DeleteBuffers(3, g->vring); gl->DeleteBuffers(3, g->cring); }
    memset(g->vring, 0, sizeof g->vring); memset(g->cring, 0, sizeof g->cring);
    memset(g->vcap, 0, sizeof g->vcap); memset(g->ccap, 0, sizeof g->ccap);
    g->vbo = g->cvbo = 0;
#else
    if (g->vbo) gl->DeleteBuffers(1, &g->vbo);
#endif
    if (g->ibo) gl->DeleteBuffers(1, &g->ibo);
#if !SP16_GPU_GBM
    if (g->cvbo) gl->DeleteBuffers(1, &g->cvbo);
#endif
    if (g->prog) gl->DeleteProgram(g->prog);
    if (g->tprog) gl->DeleteProgram(g->tprog);   /* [theme] */
    if (g->mprog) { gl->DeleteProgram(g->mprog); gl->DeleteBuffers(3, g->mvbo); gl->DeleteBuffers(3, g->mibo); g->mprog = 0; }   /* [fxpic] */
    g->fbo = g->fbotex = g->vbo = g->ibo = g->cvbo = g->prog = g->tprog = 0;
    g->gl = NULL;
}
