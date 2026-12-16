/* Text through FreeType with the unit's own font (/root/gui/pdj/fontdata/decker.ttf), unhinted like JUCE.
 * Glyph bitmaps are cached per (size, character). Our own code. */
#include <ft2build.h>
#include FT_FREETYPE_H
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "sp16.h"

typedef struct { int size, xs; unsigned ch; int w, h, left, top; long adv26; uint8_t *bm; } glyph_t;

static FT_Library g_lib;
static FT_Face g_face;
static glyph_t *g_cache;
static int g_n, g_cap;

int text_init(const char *ttf)
{
    if (FT_Init_FreeType(&g_lib)) return -1;
    if (FT_New_Face(g_lib, ttf, 0, &g_face)) { fprintf(stderr, "[sp16-mod] app: font %s not loaded\n", ttf); return -1; }
    return 0;
}

static int g_cx0, g_cy0, g_cx1 = 1 << 30, g_cy1 = 1 << 30;   /* clip box */
void text_clip(int x, int y, int w, int h)
{
    if (w <= 0 || h <= 0) { g_cx0 = g_cy0 = 0; g_cx1 = g_cy1 = 1 << 30; return; }
    g_cx0 = x; g_cy0 = y; g_cx1 = x + w; g_cy1 = y + h;
}

static int g_xscale = 100;                 /* horizontal scale in percent (JUCE Font::setHorizontalScale) */
void text_set_xscale(int pct) { g_xscale = pct > 0 ? pct : 100; }

static const glyph_t *glyph(unsigned ch, int size)
{
    glyph_t *g;
    FT_GlyphSlot s;
    int i;
    for (i = 0; i < g_n; i++)
        if (g_cache[i].ch == ch && g_cache[i].size == size && g_cache[i].xs == g_xscale) return &g_cache[i];
    if (!g_face) return NULL;
    if (g_n == g_cap) {
        glyph_t *t = realloc(g_cache, sizeof *t * (g_cap ? g_cap * 2 : 128));
        if (!t) return NULL;
        g_cache = t; g_cap = g_cap ? g_cap * 2 : 128;
    }
    FT_Set_Char_Size(g_face, (FT_F26Dot6)(size * 64 * g_xscale / 100), (FT_F26Dot6)(size * 64), 72, 72);
    if (FT_Load_Char(g_face, ch, FT_LOAD_RENDER | FT_LOAD_NO_HINTING)) return NULL;
    s = g_face->glyph;
    g = &g_cache[g_n];
    memset(g, 0, sizeof *g);
    g->size = size; g->ch = ch; g->xs = g_xscale;
    g->w = (int)s->bitmap.width; g->h = (int)s->bitmap.rows;
    g->left = s->bitmap_left; g->top = s->bitmap_top;
    g->adv26 = s->advance.x;
    if (g->w * g->h) {
        int y;
        g->bm = malloc((size_t)g->w * g->h);
        for (y = 0; y < g->h; y++) memcpy(g->bm + y * g->w, s->bitmap.buffer + y * s->bitmap.pitch, (size_t)g->w);
        if (ch == '[' || ch == ']') {          /* [files] decker.ttf has no square brackets ('[' = a paren shape); stock
                                                  draws square ones: a bar with top / bottom serifs, paren height */
            int sw = size >= 20 ? 2 : 1, sf = size / 5, x0, x;
            free(g->bm);
            g->w = sw + sf; g->left = ch == '[' ? 2 : 1; g->adv26 = (long)(g->w + 3) << 6;
            g->bm = calloc((size_t)g->w * g->h, 1);
            x0 = ch == '[' ? 0 : g->w - sw;
            for (y = 1; y < g->h - 1; y++) for (x = x0; x < x0 + sw; x++) g->bm[y * g->w + x] = 255;
            for (x = 0; x < g->w; x++) for (y = 0; y < sw; y++) g->bm[(1 + y) * g->w + x] = g->bm[(g->h - 2 - y) * g->w + x] = 255;
        }
    }
    g_n++;
    return g;
}

/* [gpu] one glyph's bitmap and metrics at the current xscale (gles.c draws text.c's own glyphs); 0 ok */
int text_glyph(unsigned ch, int size, text_glyph_t *out)
{
    const glyph_t *g = glyph(ch, size);
    if (!g) return -1;
    out->w = g->w; out->h = g->h; out->left = g->left; out->top = g->top; out->adv26 = g->adv26; out->bm = g->bm;
    return 0;
}

int text_width(const char *str, int size)
{
    long x26 = 0;
    for (; *str; str++) { const glyph_t *g = glyph((unsigned char)*str, size); if (g) x26 += g->adv26; }
    return (int)((x26 + 32) >> 6);
}

/* align: 0 left, 1 centre, 2 right inside [x, x + w); y is the baseline */
void text_draw(canvas_t *c, const char *str, int x, int y, int w, int align, int size, uint32_t rgb)
{
    long pen26;
    int tw = text_width(str, size), x0 = x;
    if (align == 1) x0 = x + (w - tw) / 2;
    else if (align == 2) x0 = x + w - tw;
    pen26 = (long)x0 << 6;
    for (; *str; str++) {
        const glyph_t *g = glyph((unsigned char)*str, size);
        int gx, gy, i, j;
        if (!g) continue;
        gx = (int)((pen26 + 32) >> 6) + g->left;
        gy = y - g->top;
        for (j = 0; j < g->h; j++) {
            int dy = gy + j;
            if (dy < 0 || dy >= c->h || dy < g_cy0 || dy >= g_cy1) continue;
            for (i = 0; i < g->w; i++) {
                int dx = gx + i, a = g->bm[j * g->w + i];
                uint32_t *d, s;
                if (!a || dx < 0 || dx >= c->w || dx < g_cx0 || dx >= g_cx1) continue;
                d = &c->px[dy * c->w + dx];
                s = *d;
                *d = (uint32_t)((((rgb >> 16 & 255) * a + (s >> 16 & 255) * (255 - a)) / 255) << 16 |
                                (((rgb >> 8 & 255) * a + (s >> 8 & 255) * (255 - a)) / 255) << 8 |
                                (((rgb & 255) * a + (s & 255) * (255 - a)) / 255));
            }
        }
        canvas_damage(c, gx, gy, g->w, g->h);
        pen26 += g->adv26;
    }
}
