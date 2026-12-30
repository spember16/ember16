/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [pbplay] stock 1.60's playhead over a waveform view while the track plays (header-only: PLAYBACK full page
 * drawRect (x-1, 2, 4, 201, 1) in c001 (black) then drawRect (x, 2, 2, 199, 1) in c091 ("playback position", white);
 * c091, SAMPLING mode the detail's drawRect pair clipped to the widget. x = round (timeToX (play position)), local
 * y 2 = the lane top. Drawn only while the player plays (PlayInfo +0x18). */
#ifndef PLAYHEAD_H
#define PLAYHEAD_H
#include <string.h>
#include "sp16.h"

#define PH_NONE (-100000)          /* not playing */
#define PH_X0(x) ((x) - 1)          /* the columns it covers: x - 1 .. x + 2 */
#define PH_W 4

static inline void playhead_fill(emit_fn emit, void *ectx, int x, int y, int w, int h, uint32_t argb)
{
    draw_op_t o;
    if (w <= 0 || h <= 0) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = argb;
    emit(ectx, &o);
}
/* outline = 1: the drawRect pair (detail, SAMPLING overview), else the fillRect pair (PLAYBACK overview), rows top ..
 * bottom (the widget's clip) */
static inline void playhead_draw(int x, int top, int bottom, int outline, emit_fn emit, void *ectx)
{
    const uint32_t blk = 0xff000000u, wht = 0xffffffffu;     /* c001, c091 */
    const int room = bottom - top + 1;
    int h;
    if (x == PH_NONE || room <= 0) return;
    if (!outline) {
        h = room < 50 ? room : 50;
        playhead_fill(emit, ectx, x - 1, top, 4, h, blk);
        playhead_fill(emit, ectx, x, top, 2, h, wht);
        return;
    }
    h = room < 201 ? room : 201;
    playhead_fill(emit, ectx, x - 1, top, 4, 1, blk);
    playhead_fill(emit, ectx, x - 1, top, 1, h, blk);
    playhead_fill(emit, ectx, x + 2, top, 1, h, blk);
    if (h == 201) playhead_fill(emit, ectx, x - 1, top + 200, 4, 1, blk);
    playhead_fill(emit, ectx, x, top, 2, room < 199 ? room : 199, wht);
}
#endif
