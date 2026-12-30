/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* C back end for draw operations: the software canvas (Mac reference renderer and the plain-C app). */
#include "sp16.h"
#include "home.h"
#include <string.h>

void render_c(void *canvas, const draw_op_t *o)
{
    canvas_t *c = canvas;
    switch (o->kind) {
    case OP_FILL: gfx_fill(c, o->x, o->y, o->w, o->h, o->argb); break;
    case OP_IMAGE:
        if (o->zoom > 1) gfx_blit_scaled(c, o->im, o->x, o->y, o->im->w * o->zoom, o->im->h * o->zoom, o->opacity, o->tint);   /* [plaits-screen] */
        else if (o->sx || o->sy) gfx_blit_from(c, o->im, o->x, o->y, o->w, o->h, o->sx, o->sy, o->opacity, o->tint);   /* [optui] */
        else if (o->w == o->im->w && o->h == o->im->h) gfx_blit(c, o->im, o->x, o->y, o->opacity, o->tint);
        else gfx_blit_tiled(c, o->im, o->x, o->y, o->w, o->h, o->opacity, o->tint);
        break;
    case OP_IMAGE_XF:
        gfx_blit_xf(c, o->im, o->x, o->y, o->opacity, o->tint, o->angle, o->px, o->py, o->arc_from, o->arc_to);
        break;
    case OP_MESH: gfx_mesh(c, o->mesh, 0.0f, 0.0f); break;      /* [fxpic] */
    case OP_TEXT:
        text_set_xscale(o->xscale);
        if (o->h > 0) text_clip(o->x, (o->clip_y ? o->clip_y : o->y - o->h) - 8, o->w, o->h + 16);   /* left/right only */
        if (o->ellipsis && text_width(o->text, o->size) > o->w) {     /* shorten to fit, ending in "..." */
            char b[96];
            size_t n = strlen(o->text);
            if (n > sizeof b - 4) n = text_cut(o->text, sizeof b - 4);
            while (n > 0) {
                memcpy(b, o->text, n); strcpy(b + n, "...");
                if (text_width(b, o->size) <= o->w) break;
                n = text_cut(o->text, n - 1);
            }
            text_draw(c, b, o->x, o->y, o->w, o->align, o->size, o->argb);
        } else text_draw(c, o->text, o->x, o->y, o->w, o->align, o->size, o->argb);
        text_clip(0, 0, 0, 0);
        text_set_xscale(100);
        break;
    }
}

void home_draw(canvas_t *c, home_model_t *m)
{
    home_walk(m, render_c, c);
}
