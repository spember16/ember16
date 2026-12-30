/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [system] TOUCH PANEL CALIBRATION screen (see touchcal.h). */
#include <string.h>
#include "touchcal.h"

const int TOUCHCAL_TARGET[4][2] = { { 40, 29 }, { 760, 29 }, { 40, 434 }, { 760, 434 } };

static void fill(emit_fn emit, void *ectx, int x, int y, int w, int h, uint32_t c)
{
    draw_op_t o;
    memset(&o, 0, sizeof o);
    o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = c;
    emit(ectx, &o);
}

void touchcal_walk(int target, int retry, emit_fn emit, void *ectx)
{
    draw_op_t t;
    int cx, cy;
    fill(emit, ectx, 0, 0, 800, 479, 0xffffffff);
    fill(emit, ectx, 0, 479, 800, 1, 0xff010201);
    memset(&t, 0, sizeof t);
    t.kind = OP_TEXT; t.text = "TOUCH PANEL CALIBRATION"; t.x = 0; t.w = 800; t.y = 248; t.h = 30; t.clip_y = 225;
    t.align = 1; t.size = 21; t.xscale = 90; t.argb = 0xff000000;
    emit(ectx, &t);
    if (retry) {   /* [calcheck] the last four points did not line up */
        t.text = "THE POINTS DID NOT LINE UP. TAP EACH CROSS AGAIN, ONE FINGER ONLY"; t.y = 290; t.clip_y = 270;
        t.size = 16; t.argb = 0xffc00000;
        emit(ectx, &t);
    }
    if (target < 0 || target > 3) return;
    cx = TOUCHCAL_TARGET[target][0]; cy = TOUCHCAL_TARGET[target][1];
    fill(emit, ectx, cx - 22, cy - 22, 44, 44, 0xff000000);       /* square x cx-22..cx+21 */
    fill(emit, ectx, cx - 1, cy - 22, 2, 44, 0xffffffff);         /* cross: columns cx-1, cx; rows cy-1, cy */
    fill(emit, ectx, cx - 22, cy - 1, 44, 2, 0xffffffff);
}
