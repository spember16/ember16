/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [voice] TRACK MENU > PLAYBACK / AMP ENVELOPE / LFO: the shared TRACK MENU frame with that block focused + the dock.
 * Stock rules (read off private/ref/stock_pages/tm_*.png, stock 1.60 emulator): title "HOME > TRACK MENU", the
 * focused block framed (3fcs), dock header p0518_headplayback / p0519_headampenvelope / p0522_headlfo in place of
 * headtN. All of it is drawn by src/trackmenu.c. */
#include <string.h>
#include "sp16.h"
#include "home.h"
#include "voicepage.h"

void voicepage_walk(voicepage_model_t *m, emit_fn emit, void *ectx)
{
    if (m->tm) {
        m->tm->home = m->home;
        m->tm->focus = m->focus == VP_PLAYBACK ? TM_PLAYBACK : m->focus == VP_AMP ? TM_AMP : TM_LFO;
        trackmenu_walk_frame(m->tm, emit, ectx);
    } else {
        draw_op_t o;
        memset(&o, 0, sizeof o);
        o.kind = OP_FILL; o.w = SCREEN_W; o.h = SCREEN_H; o.argb = 0xff000000u;
        emit(ectx, &o);
    }
    trackmenu_walk_dock(m->knob, m->dock_head, emit, ectx);
}
