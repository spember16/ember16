/* Software compositor: opaque 0x00RRGGBB canvas, straight-alpha sources, a damage box per frame. */
#include <math.h>
#include <stdlib.h>
#include "sp16.h"

canvas_t *canvas_new(int w, int h)
{
    canvas_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->w = w; c->h = h;
    c->px = calloc((size_t)w * h, 4);
    if (!c->px) { free(c); return NULL; }
    c->dirty.x0 = 0; c->dirty.y0 = 0; c->dirty.x1 = w; c->dirty.y1 = h;
    return c;
}

void canvas_damage(canvas_t *c, int x, int y, int w, int h)
{
    int x1 = x + w, y1 = y + h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x1 > c->w) x1 = c->w;
    if (y1 > c->h) y1 = c->h;
    if (x >= x1 || y >= y1) return;
    if (c->dirty.x0 >= c->dirty.x1) { c->dirty.x0 = x; c->dirty.y0 = y; c->dirty.x1 = x1; c->dirty.y1 = y1; return; }
    if (x < c->dirty.x0) c->dirty.x0 = x;
    if (y < c->dirty.y0) c->dirty.y0 = y;
    if (x1 > c->dirty.x1) c->dirty.x1 = x1;
    if (y1 > c->dirty.y1) c->dirty.y1 = y1;
}

static inline uint32_t blend(uint32_t dst, uint32_t src, int a)   /* a 0..255 */
{
    uint32_t rb, g;
    if (a >= 255) return src & 0xffffff;
    if (a <= 0) return dst;
    rb = ((src & 0xff00ff) * a + (dst & 0xff00ff) * (255 - a) + 0x800080) ;
    g = ((src & 0x00ff00) * a + (dst & 0x00ff00) * (255 - a) + 0x008000);
    /* divide by 255 (approx: (v + (v >> 8)) >> 8) per channel */
    rb = ((rb + ((rb >> 8) & 0xff00ff)) >> 8) & 0xff00ff;
    g = ((g + ((g >> 8) & 0x00ff00)) >> 8) & 0x00ff00;
    return rb | g;
}

static inline uint32_t tinted(uint32_t s, uint32_t tint)
{
    uint32_t r, g, b;
    if (!tint) return s;
    r = ((s >> 16 & 0xff) * (tint >> 16 & 0xff) + 127) / 255;
    g = ((s >> 8 & 0xff) * (tint >> 8 & 0xff) + 127) / 255;
    b = ((s & 0xff) * (tint & 0xff) + 127) / 255;
    return (s & 0xff000000u) | r << 16 | g << 8 | b;
}

void gfx_fill(canvas_t *c, int x, int y, int w, int h, uint32_t argb)
{
    int i, j, x1 = x + w, y1 = y + h, a = (int)(argb >> 24);
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x1 > c->w) x1 = c->w;
    if (y1 > c->h) y1 = c->h;
    for (j = y; j < y1; j++)
        for (i = x; i < x1; i++) c->px[j * c->w + i] = blend(c->px[j * c->w + i], argb, a);
    canvas_damage(c, x, y, x1 - x, y1 - y);
}

void gfx_frame(canvas_t *c, int x, int y, int w, int h, int t, uint32_t argb)
{
    gfx_fill(c, x, y, w, t, argb);
    gfx_fill(c, x, y + h - t, w, t, argb);
    gfx_fill(c, x, y + t, t, h - 2 * t, argb);
    gfx_fill(c, x + w - t, y + t, t, h - 2 * t, argb);
}

void gfx_blit_scaled(canvas_t *c, const image_t *im, int x, int y, int w, int h, int opacity, uint32_t tint)
{
    int i, j;
    if (!im || w <= 0 || h <= 0) return;
    for (j = 0; j < h; j++) {
        int dy = y + j, sy = j * im->h / h;
        if (dy < 0 || dy >= c->h) continue;
        for (i = 0; i < w; i++) {
            int dx = x + i, sx = i * im->w / w;
            uint32_t s;
            int a;
            if (dx < 0 || dx >= c->w) continue;
            s = tinted(im->px[sy * im->w + sx], tint);
            a = (int)(s >> 24) * opacity / 100;
            c->px[dy * c->w + dx] = blend(c->px[dy * c->w + dx], s, a);
        }
    }
    canvas_damage(c, x, y, w, h);
}

void gfx_blit(canvas_t *c, const image_t *im, int x, int y, int opacity, uint32_t tint)
{
    if (im) gfx_blit_scaled(c, im, x, y, im->w, im->h, opacity, tint);
}

/* repeat the picture to fill w x h (skin slices are tiled, not stretched) */
void gfx_blit_tiled(canvas_t *c, const image_t *im, int x, int y, int w, int h, int opacity, uint32_t tint)
{
    int i, j;
    if (!im || w <= 0 || h <= 0) return;
    for (j = 0; j < h; j++) {
        int dy = y + j, sy = j % im->h;
        if (dy < 0 || dy >= c->h) continue;
        for (i = 0; i < w; i++) {
            int dx = x + i, sx = i % im->w, a;
            uint32_t s;
            if (dx < 0 || dx >= c->w) continue;
            s = tinted(im->px[sy * im->w + sx], tint);
            a = (int)(s >> 24) * opacity / 100;
            c->px[dy * c->w + dx] = blend(c->px[dy * c->w + dx], s, a);
        }
    }
    canvas_damage(c, x, y, w, h);
}

/* [merge] OP_IMAGE_XF: rotated (about px, py) and pie-masked picture, bilinear on premultiplied pixels */
void gfx_blit_xf(canvas_t *c, const image_t *im, int x, int y, int opacity, uint32_t tint,
                 float angle, float px, float py, float arc_from, float arc_to)
{
    const float PI = 3.14159265f;
    const float ra = angle * PI / 180.0f, cs = cosf(ra), sn = sinf(ra);
    const int masked = arc_to > arc_from;
    float r = 0, cx[4], cy[4];
    int i, j, x0, y0, x1, y1, k;
    if (!im) return;
    /* the turned picture's bounding box */
    cx[0] = (float)x; cy[0] = (float)y; cx[1] = (float)(x + im->w); cy[1] = (float)y;
    cx[2] = (float)x; cy[2] = (float)(y + im->h); cx[3] = (float)(x + im->w); cy[3] = (float)(y + im->h);
    x0 = c->w; y0 = c->h; x1 = 0; y1 = 0;
    for (k = 0; k < 4; k++) {
        const float dx = cx[k] - px, dy = cy[k] - py;
        const float tx = px + dx * cs - dy * sn, ty = py + dx * sn + dy * cs;
        if ((int)floorf(tx) < x0) x0 = (int)floorf(tx);
        if ((int)floorf(ty) < y0) y0 = (int)floorf(ty);
        if ((int)ceilf(tx) + 1 > x1) x1 = (int)ceilf(tx) + 1;
        if ((int)ceilf(ty) + 1 > y1) y1 = (int)ceilf(ty) + 1;
    }
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > c->w) x1 = c->w;
    if (y1 > c->h) y1 = c->h;
    (void)r;
    for (j = y0; j < y1; j++)
        for (i = x0; i < x1; i++) {
            const float dx = i + 0.5f - px, dy = j + 0.5f - py;
            float sx, sy, fx, fy, acc[4] = {0, 0, 0, 0};
            int ix, iy, q;
            if (masked) {
                float a = atan2f(dx, -dy) * 180.0f / PI;        /* 0 = up, clockwise */
                if (a < arc_from) a += 360.0f;
                if (a < arc_from || a > arc_to) continue;
            }
            /* back into the picture: rotate by -angle */
            sx = px + dx * cs + dy * sn - x - 0.5f;
            sy = py - dx * sn + dy * cs - y - 0.5f;
            ix = (int)floorf(sx); iy = (int)floorf(sy); fx = sx - ix; fy = sy - iy;
            if (ix < -1 || iy < -1 || ix >= im->w || iy >= im->h) continue;
            for (q = 0; q < 4; q++) {
                const int qx = ix + (q & 1), qy = iy + (q >> 1);
                const float w = ((q & 1) ? fx : 1 - fx) * ((q >> 1) ? fy : 1 - fy);
                uint32_t p;
                float a;
                if (qx < 0 || qy < 0 || qx >= im->w || qy >= im->h) continue;
                p = tinted(im->px[qy * im->w + qx], tint);
                a = (float)(p >> 24) * w;
                acc[0] += a; acc[1] += (float)(p >> 16 & 255) * a; acc[2] += (float)(p >> 8 & 255) * a; acc[3] += (float)(p & 255) * a;
            }
            if (acc[0] <= 0.5f) continue;
            {
                const uint32_t s = (uint32_t)(acc[1] / acc[0] + 0.5f) << 16 | (uint32_t)(acc[2] / acc[0] + 0.5f) << 8 | (uint32_t)(acc[3] / acc[0] + 0.5f);
                const int a = (int)(acc[0] + 0.5f) * opacity / 100;
                c->px[j * c->w + i] = blend(c->px[j * c->w + i], s, a);
            }
        }
    if (x1 > x0 && y1 > y0) canvas_damage(c, x0, y0, x1 - x0, y1 - y0);
}
