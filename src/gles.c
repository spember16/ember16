/* [gpu] GL ES 2 back end for draw_op_t (see gles.h for the design and the pixel rules). Our own code. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gles.h"
#include "theme.h"

#define FLOATS_PER_VERT 20
#define VERTS_PER_QUAD 4
#define MAX_QUADS_PER_DRAW 16000            /* 16-bit indices: 64000 vertices */
#define MAX_RECTS 8
#define HIST 4                              /* damage boxes kept for EGL_EXT_buffer_age */

enum { M_FILL = 0, M_PIC = 1, M_XF = 2 };

/* ---------------------------------------------------------------- atlas (builder side) */
typedef struct { int y, h, x; } shelf_t;
typedef struct { shelf_t *sh; int nsh, capsh, ybot; long used; } page_t;
typedef struct { const void *key; int page, x, y, w, h, dirty; } slot_t;

typedef struct { int page, x, y, w, h; size_t off; } upload_t;
typedef struct { int page, first, n; } batch_t;

struct gles_frame {
    float *v; int nq, capq;
    batch_t *b; int nb, capb;
    upload_t *up; int nup, capup;
    uint8_t *stage; size_t nstage, capstage;
    rect_t rect[MAX_RECTS]; int nrect;      /* nrect 0 = full screen */
    int npages;
    gles_stats_t st;
};

struct gles {
    /* builder */
    int page, maxpages;
    page_t *pages; int npages, cappages;
    slot_t *slots; int capslots, nslots;    /* open addressing on the key pointer */
    gles_frame_t *f;
    rect_t cull[MAX_RECTS]; int ncull;
    uint32_t test_tint;
    int warned_full;
    /* GL side */
    const gl_api_t *gl;
    int w, h, fbo_on, no_window;
    unsigned winfbo;                        /* the window: 0 (testing: another FBO) */
    unsigned prog, fbo, fbotex, vbo, ibo, cvbo, *tex; int ntex, captex;
    int u_scr, u_flip, u_tex, u_inv;
    unsigned tprog;                         /* [theme] the copy-through-theme program (0 = none: no theme on the GPU) */
    int t_scr, t_flip, t_tex, t_inv, t_ramp, t_lmad, t_acc, t_tk;
    int warned_theme;
    rect_t hist[HIST]; int nhist;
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
    free(g->pages); free(g->slots); free(g->tex);
    free(g);
}

gles_frame_t *gles_frame_new(void) { return calloc(1, sizeof(gles_frame_t)); }
void gles_frame_free(gles_frame_t *f)
{
    if (!f) return;
    free(f->v); free(f->b); free(f->up); free(f->stage);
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

/* shelf packing with a 1-texel gutter: the best-fitting shelf of a page, else a new shelf, else the next page */
static int pack(gles_t *g, int w, int h, int *pg, int *px, int *py)
{
    const int W = w + 1, H = h + 1;
    int p, s;
    if (W > g->page || H > g->page) return -1;
    for (p = 0; p <= g->npages && p < g->maxpages; p++) {
        page_t *P;
        int best = -1;
        if (p == g->npages) {
            if (grow((void **)&g->pages, &g->cappages, g->npages + 1, sizeof(page_t))) return -1;
            memset(&g->pages[p], 0, sizeof g->pages[p]);
            g->npages++;
        }
        P = &g->pages[p];
        for (s = 0; s < P->nsh; s++)
            if (P->sh[s].h >= H && P->sh[s].h <= H + H / 2 + 2 && P->sh[s].x + W <= g->page &&
                (best < 0 || P->sh[s].h < P->sh[best].h)) best = s;
        if (best < 0 && P->ybot + H <= g->page) {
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

/* staging: straight 0xAARRGGBB -> R,G,B,A bytes (GLES 2 has no BGRA upload in core) */
static int stage_upload(gles_t *g, slot_t *s, const uint32_t *px, const uint8_t *cov)
{
    gles_frame_t *f = g->f;
    const size_t n = (size_t)s->w * s->h * 4;
    uint8_t *d;
    int i;
    if (f->nstage + n > f->capstage) {
        size_t nc = f->capstage ? f->capstage : 65536;
        uint8_t *t;
        while (nc < f->nstage + n) nc *= 2;
        t = realloc(f->stage, nc);
        if (!t) return -1;
        f->stage = t; f->capstage = nc;
    }
    if (grow((void **)&f->up, &f->capup, f->nup + 1, sizeof(upload_t))) return -1;
    d = f->stage + f->nstage;
    if (px)
        for (i = 0; i < s->w * s->h; i++) {
            const uint32_t p = px[i];
            d[4 * i] = (uint8_t)(p >> 16); d[4 * i + 1] = (uint8_t)(p >> 8); d[4 * i + 2] = (uint8_t)p; d[4 * i + 3] = (uint8_t)(p >> 24);
        }
    else
        for (i = 0; i < s->w * s->h; i++) { d[4 * i] = d[4 * i + 1] = d[4 * i + 2] = 255; d[4 * i + 3] = cov[i]; }
    f->up[f->nup].page = s->page; f->up[f->nup].x = s->x; f->up[f->nup].y = s->y;
    f->up[f->nup].w = s->w; f->up[f->nup].h = s->h; f->up[f->nup].off = f->nstage;
    f->nup++;
    f->nstage += n;
    f->st.uploads++; f->st.upload_px += s->w * s->h;
    s->dirty = 0;
    return 0;
}

static slot_t *image_slot(gles_t *g, const image_t *im)
{
    slot_t *s = slot_find(g, im);
    if (s && (s->w != im->w || s->h != im->h)) { s->key = NULL; g->nslots--; s = NULL; }   /* resized: place anew */
    if (s && s->dirty) { if (stage_upload(g, s, im->px, NULL)) return NULL; }
    if (s) return s;
    {
        int pg, x, y;
        if (im->w <= 0 || im->h <= 0 || pack(g, im->w, im->h, &pg, &x, &y)) {
            if (!g->warned_full) { fprintf(stderr, "[sp16-mod] gpu: atlas full (%d pages of %d), %dx%d picture not drawn\n", g->npages, g->page, im->w, im->h); g->warned_full = 1; }
            return NULL;
        }
        s = slot_add(g, im);
        if (!s) return NULL;
        s->page = pg; s->x = x; s->y = y; s->w = im->w; s->h = im->h;
        if (stage_upload(g, s, im->px, NULL)) return NULL;
        return s;
    }
}

static slot_t *glyph_slot(gles_t *g, const text_glyph_t *t)
{
    slot_t *s = slot_find(g, t->bm);
    int pg, x, y;
    if (s) return s;
    if (pack(g, t->w, t->h, &pg, &x, &y)) return NULL;
    s = slot_add(g, t->bm);
    if (!s) return NULL;
    s->page = pg; s->x = x; s->y = y; s->w = t->w; s->h = t->h;
    if (stage_upload(g, s, NULL, t->bm)) return NULL;
    return s;
}

void gles_dynamic(gles_t *g, const image_t *im) { slot_t *s = slot_find(g, im); if (s) s->dirty = 1; }
int gles_reserve(gles_t *g, const image_t *im) { return im && image_slot(g, im) ? 0 : -1; }

/* ---------------------------------------------------------------- frame building */
void gles_begin(gles_t *g, gles_frame_t *f, const rect_t *damage, int n)
{
    int i;
    g->f = f;
    f->nq = f->nb = f->nup = 0; f->nstage = 0;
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
    g->f->npages = g->npages;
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

/* one quad: screen box x0..x1, y0..y1; local texel coords at the box corners lx0..; the rest per vertex */
static void quad(gles_t *g, int page, int mode, float x0, float y0, float x1, float y1, float lx0, float ly0,
                 const slot_t *s, uint32_t rgb, float param, const float xf[4], const float xf2[4])
{
    gles_frame_t *f = g->f;
    float *v;
    int k;
    if (grow((void **)&f->v, &f->capq, f->nq + 1, sizeof(float) * FLOATS_PER_VERT * VERTS_PER_QUAD)) return;
    if (f->nb == 0 || (page >= 0 && f->b[f->nb - 1].page >= 0 && f->b[f->nb - 1].page != page) ||
        f->b[f->nb - 1].n >= MAX_QUADS_PER_DRAW) {
        if (grow((void **)&f->b, &f->capb, f->nb + 1, sizeof(batch_t))) return;
        f->b[f->nb].page = page; f->b[f->nb].first = f->nq; f->b[f->nb].n = 0;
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
    f->b[f->nb - 1].n++;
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
        if (n > sizeof b - 4) n = sizeof b - 4;
        while (n > 0) {
            memcpy(b, o->text, n); strcpy(b + n, "...");
            if (text_width(b, o->size) <= o->w) break;
            n--;
        }
        if (n == 0) strcpy(b, "...");
        str = b;
    }
    tw = text_width(str, o->size);
    x0 = o->x;
    if (o->align == 1) x0 = o->x + (o->w - tw) / 2;
    else if (o->align == 2) x0 = o->x + o->w - tw;
    pen26 = (long)x0 << 6;
    for (; *str; str++) {
        text_glyph_t t;
        if (text_glyph((unsigned char)*str, o->size, &t) == 0) {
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
        if (s) pic_box(g, s, o->x, o->y, o->w, o->h, 0, 0, tint_of(g, o->tint), o->opacity, -(1 << 30), -(1 << 30), 1 << 30, 1 << 30);
        break;
    }
    case OP_IMAGE_XF: {
        const slot_t *s;
        if (!o->im) return;
        s = image_slot(g, o->im);
        if (s) xf_op(g, o, s);
        break;
    }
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
    gl->Disable(GLV_DITHER);                                   /* the unit's surface is RGB565: no dithering */
    gl->Disable(GLV_DEPTH_TEST);
    gl->Disable(GLV_CULL_FACE);
    gl->Enable(GLV_BLEND);
    gl->BlendFunc(GLV_SRC_ALPHA, GLV_ONE_MINUS_SRC_ALPHA);
    gl->PixelStorei(GLV_UNPACK_ALIGNMENT, 1);
    gl->PixelStorei(GLV_PACK_ALIGNMENT, 1);
    gl->GenBuffers(1, &g->vbo); gl->GenBuffers(1, &g->ibo); gl->GenBuffers(1, &g->cvbo);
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
    gl->Uniform2f(g->u_inv, 1.0f / (float)g->page, 1.0f / (float)g->page);
}

static void draw_batches(gles_t *g, const gles_frame_t *f)
{
    const gl_api_t *gl = g->gl;
    int i;
    for (i = 0; i < f->nb; i++) {
        bind_page(g, f->b[i].page);
        attribs(gl, (size_t)f->b[i].first);
        gl->DrawElements(GLV_TRIANGLES, f->b[i].n * 6, GLV_UNSIGNED_SHORT, 0);
    }
}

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

int gles_gl_draw(gles_t *g, gles_frame_t *f, int buffer_age)
{
    const gl_api_t *gl = g->gl;
    int i;
    unsigned e;
    /* new atlas pages, then this frame's uploads */
    if (f->npages > g->ntex) {
        if (grow((void **)&g->tex, &g->captex, f->npages, sizeof(unsigned))) return GLV_OUT_OF_MEMORY;
        for (i = g->ntex; i < f->npages; i++) {
            gl->GenTextures(1, &g->tex[i]);
            gl->BindTexture(GLV_TEXTURE_2D, g->tex[i]);
            gl->TexParameteri(GLV_TEXTURE_2D, GLV_TEXTURE_MIN_FILTER, GLV_NEAREST);
            gl->TexParameteri(GLV_TEXTURE_2D, GLV_TEXTURE_MAG_FILTER, GLV_NEAREST);
            gl->TexParameteri(GLV_TEXTURE_2D, GLV_TEXTURE_WRAP_S, GLV_CLAMP_TO_EDGE);
            gl->TexParameteri(GLV_TEXTURE_2D, GLV_TEXTURE_WRAP_T, GLV_CLAMP_TO_EDGE);
            gl->TexImage2D(GLV_TEXTURE_2D, 0, GLV_RGBA, g->page, g->page, 0, GLV_RGBA, GLV_UNSIGNED_BYTE, NULL);
        }
        g->ntex = f->npages;
    }
    for (i = 0; i < f->nup; i++) {
        const upload_t *u = &f->up[i];
        gl->BindTexture(GLV_TEXTURE_2D, g->tex[u->page]);
        gl->TexSubImage2D(GLV_TEXTURE_2D, 0, u->x, u->y, u->w, u->h, GLV_RGBA, GLV_UNSIGNED_BYTE, f->stage + u->off);
    }
    if (f->nrect < 0 || f->nq == 0) {                          /* uploads only */
        e = gl->GetError();
        return e == GLV_NO_ERROR ? 0 : (int)e;
    }
    gl->BindBuffer(GLV_ARRAY_BUFFER, g->vbo);
    gl->BufferData(GLV_ARRAY_BUFFER, (long)((size_t)f->nq * VERTS_PER_QUAD * FLOATS_PER_VERT * 4), f->v, GLV_STREAM_DRAW);
    gl->BindBuffer(GLV_ELEMENT_ARRAY_BUFFER, g->ibo);
    if (g->fbo_on) {
        rect_t cur, cp[HIST + 1];
        int ncp = 0;
        gl->BindFramebuffer(GLV_FRAMEBUFFER, g->fbo);
        gl->Viewport(0, 0, g->w, g->h);
        gl->Uniform1f(g->u_flip, 1.0f);                        /* kept frame: GL row r = screen row r */
        gl->Enable(GLV_SCISSOR_TEST);
        gl->Enable(GLV_BLEND);
        if (f->nrect == 0) { gl->Scissor(0, 0, g->w, g->h); draw_batches(g, f); }
        else for (i = 0; i < f->nrect; i++) {
            const rect_t r = f->rect[i];
            gl->Scissor(r.x0, r.y0, r.x1 - r.x0, r.y1 - r.y0);
            draw_batches(g, f);
        }
        /* to the window: this frame's box, plus the boxes of the frames the buffer has missed */
        cur = bbox(f, g->w, g->h);
        cp[ncp++] = cur;
        if (buffer_age >= 1 && buffer_age - 1 <= g->nhist)
            for (i = 0; i < buffer_age - 1; i++) cp[ncp++] = g->hist[i];
        else { cp[0].x0 = 0; cp[0].y0 = 0; cp[0].x1 = g->w; cp[0].y1 = g->h; ncp = 1; }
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
            const int themed = th != THEME_STOCK && g->tprog && gl->Uniform3f && gl->Uniform4f;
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
            for (i = 0; i < ncp; i++) {
                const rect_t r = cp[i];
                gl->Scissor(r.x0, g->h - r.y1, r.x1 - r.x0, r.y1 - r.y0);
                copy_rect(g, r, M_PIC);
            }
            if (themed) gl->UseProgram(g->prog);
        }
        gl->Enable(GLV_BLEND);
        gl->Disable(GLV_SCISSOR_TEST);
    } else {                                                   /* no kept frame: the whole frame into the window */
        if (theme_get() != THEME_STOCK && !g->warned_theme) {   /* [theme] only the kept-frame copy recolours */
            fprintf(stderr, "[sp16-mod] gpu: no kept frame, theme %s not shown\n", theme_name(theme_get()));
            g->warned_theme = 1;
        }
        gl->BindFramebuffer(GLV_FRAMEBUFFER, g->winfbo);
        gl->Viewport(0, 0, g->w, g->h);
        gl->Uniform1f(g->u_flip, -1.0f);
        gl->Disable(GLV_SCISSOR_TEST);
        gl->Enable(GLV_BLEND);
        draw_batches(g, f);
    }
    e = gl->GetError();
    return e == GLV_NO_ERROR ? 0 : (int)e;
}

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
    if (g->vbo) gl->DeleteBuffers(1, &g->vbo);
    if (g->ibo) gl->DeleteBuffers(1, &g->ibo);
    if (g->cvbo) gl->DeleteBuffers(1, &g->cvbo);
    if (g->prog) gl->DeleteProgram(g->prog);
    if (g->tprog) gl->DeleteProgram(g->tprog);   /* [theme] */
    g->fbo = g->fbotex = g->vbo = g->ibo = g->cvbo = g->prog = g->tprog = 0;
    g->gl = NULL;
}
