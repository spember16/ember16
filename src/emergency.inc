/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [emergency] (included by skin.c, never compiled alone) The screen EMBER16 shows when its own asset set (own_assets: assets.pak + font) is missing or damaged:
 * white text on black, from a bitmap font compiled into the binary (src/emergency_font.h, Ember16 Sans, SIL OFL 1.1),
 * so it needs no file at all. Built once as one 800 x 480 picture; the renderers draw it as a plain OP_IMAGE (the X /
 * JUCE path, the 6.12 CPU path and the GPU atlas all take any image_t). Our own code. */
#include "emergency_font.h"

static image_t g_em;
static int g_em_on;

int emergency_active(void) { return g_em_on; }

/* one line of text at x, baseline y (size 0 = title, 1 = body); returns the x after it */
static int em_text(image_t *im, int x, int y, int sz, const char *s, uint32_t rgb)
{
    const emglyph_t *G = sz ? em_glyph1 : em_glyph0;
    const unsigned char *A = sz ? em_alpha1 : em_alpha0;
    for (; *s; s++) {
        const int c = (unsigned char)*s < 32 || (unsigned char)*s > 126 ? '?' : (unsigned char)*s;
        const emglyph_t *g = &G[c - 32];
        int gx, gy;
        for (gy = 0; gy < g->h; gy++)
            for (gx = 0; gx < g->w; gx++) {
                const int px = x + g->left + gx, py = y - g->top + gy;
                const unsigned a = A[g->off + gy * g->w + gx];
                uint32_t *d;
                if (!a || px < 0 || py < 0 || px >= im->w || py >= im->h) continue;
                d = &im->px[py * im->w + px];
                {   /* over the opaque ground: blend per channel */
                    const unsigned r = ((rgb >> 16 & 255) * a + (*d >> 16 & 255) * (255 - a)) / 255;
                    const unsigned gg = ((rgb >> 8 & 255) * a + (*d >> 8 & 255) * (255 - a)) / 255;
                    const unsigned b = ((rgb & 255) * a + (*d & 255) * (255 - a)) / 255;
                    *d = 0xff000000u | r << 16 | gg << 8 | b;
                }
            }
        x += g->adv;
    }
    return x;
}
static int em_width(int sz, const char *s)
{
    const emglyph_t *G = sz ? em_glyph1 : em_glyph0;
    int w = 0;
    for (; *s; s++) w += G[((unsigned char)*s < 32 || (unsigned char)*s > 126 ? '?' : (unsigned char)*s) - 32].adv;
    return w;
}
/* a long path: broken into lines that fit (at '/' where it can), at most 3 lines */
static int em_wrapped(image_t *im, int x, int y, int maxw, const char *s, uint32_t rgb)
{
    char line[256];
    int lines = 0;
    while (*s && lines < 3) {
        size_t n = strlen(s), cut = n;
        if (n >= sizeof line) n = cut = sizeof line - 1;
        memcpy(line, s, n); line[n] = 0;
        while (cut > 1 && em_width(1, line) > maxw) {
            char *sl;
            line[--cut] = 0;
            if ((sl = strrchr(line, '/')) && sl > line + 8 && em_width(1, line) <= maxw) { cut = (size_t)(sl - line) + 1; line[cut] = 0; }
        }
        em_text(im, x, y, 1, line, rgb);
        s += cut; y += em_line1; lines++;
    }
    return y;
}

const image_t *emergency_build(const char *dir, const char *why, const char *version)
{
    int y, i;
    char b[320];
    if (!g_em.px) { g_em.w = SCREEN_W; g_em.h = SCREEN_H; g_em.px = malloc((size_t)SCREEN_W * SCREEN_H * 4); }
    if (!g_em.px) return NULL;
    for (i = 0; i < SCREEN_W * SCREEN_H; i++) g_em.px[i] = 0xff000000u;
    y = 70;
    em_text(&g_em, 40, y, 0, "EMBER16: art pack missing or damaged", 0xffffff);
    y += em_line0 + 16;
    snprintf(b, sizeof b, "%s", why && *why ? why : "own_assets/assets.pak not found");
    em_text(&g_em, 40, y, 1, b, 0xffb070);
    y += em_line1 + 8;
    em_text(&g_em, 40, y, 1, "Looked in:", 0xc0c0c0);
    y = em_wrapped(&g_em, 150, y, SCREEN_W - 190, dir && *dir ? dir : "(no folder)", 0xc0c0c0) + 12;
    em_text(&g_em, 40, y, 1, "Reinstall EMBER16 (copy the whole app folder).", 0xffffff);
    y += em_line1 + 8;
    em_text(&g_em, 40, y, 1, "Hold SHIFT + BACK for 2 s to return to the boot menu.", 0xffffff);
    snprintf(b, sizeof b, "EMBER16 %s", version && *version ? version : "");
    em_text(&g_em, 40, SCREEN_H - 30, 1, b, 0x909090);
    g_em_on = 1;
    return &g_em;
}

void emergency_walk(emit_fn emit, void *ectx)
{
    draw_op_t o;
    if (!g_em_on || !g_em.px) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_IMAGE; o.im = &g_em; o.x = 0; o.y = 0; o.w = g_em.w; o.h = g_em.h; o.opacity = 100;
    emit(ectx, &o);
}
