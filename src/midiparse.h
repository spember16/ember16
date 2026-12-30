/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [ember16-612] A MIDI byte-stream parser (running status, real-time bytes anywhere, SysEx up to 64 bytes) for the
 * raw MIDI backend on Linux 6.12 (src/midi_raw.c: the DIN port as an ALSA rawmidi device, no sequencer). Pure,
 * header-only; tested on the Mac by tools/plat612_test.c. Output: the same midi_in_event_t the sequencer path gives. */
#ifndef SP16_MIDIPARSE_H
#define SP16_MIDIPARSE_H
#include <string.h>
#include "midi_in.h"

typedef struct {
    unsigned char status;          /* running status (0 = none) */
    unsigned char data[2];
    int have, need;
    unsigned char sx[64]; int sxn, insx;
} midiparse_t;

static inline void midiparse_init(midiparse_t *p) { memset(p, 0, sizeof *p); }

static inline int midiparse_data_len(unsigned char st)
{
    switch (st & 0xF0) {
    case 0xC0: case 0xD0: return 1;
    case 0x80: case 0x90: case 0xA0: case 0xB0: case 0xE0: return 2;
    default: break;
    }
    switch (st) { case 0xF1: case 0xF3: return 1; case 0xF2: return 2; default: return 0; }
}

/* one byte in; 1 = *ev holds a complete event (type, raw/len or sx/sxlen, value), 0 = nothing yet.
 * client / port / t are left for the caller. */
static inline int midiparse_byte(midiparse_t *p, unsigned char b, midi_in_event_t *ev)
{
    if (b >= 0xF8) {                                           /* real-time: anywhere, does not touch running status */
        memset(ev, 0, sizeof *ev);
        ev->raw[0] = b; ev->len = 1;
        ev->type = b == 0xF8 ? MIDI_EV_CLOCK : b == 0xFA ? MIDI_EV_START : b == 0xFB ? MIDI_EV_CONTINUE
                 : b == 0xFC ? MIDI_EV_STOP : MIDI_EV_OTHER;
        return 1;
    }
    if (b == 0xF0) { p->insx = 1; p->sxn = 0; p->sx[p->sxn++] = b; p->status = 0; return 0; }
    if (b == 0xF7) {
        if (!p->insx) return 0;
        p->insx = 0;
        if (p->sxn < (int)sizeof p->sx) p->sx[p->sxn++] = b;
        memset(ev, 0, sizeof *ev);
        ev->type = MIDI_EV_SYSEX; memcpy(ev->sx, p->sx, (size_t)p->sxn); ev->sxlen = p->sxn;
        return 1;
    }
    if (b & 0x80) {                                            /* a status byte ends a SysEx without F7 */
        p->insx = 0;
        p->have = 0;
        p->need = midiparse_data_len(b);
        if (b >= 0xF0) {                                       /* system common: no running status */
            p->status = 0;
            if (p->need == 0) { memset(ev, 0, sizeof *ev); ev->type = MIDI_EV_OTHER; ev->raw[0] = b; ev->len = 1; return 1; }
            p->status = b;                                     /* F1 / F2 / F3: its data bytes follow */
            return 0;
        }
        p->status = b;
        return 0;
    }
    if (p->insx) { if (p->sxn < (int)sizeof p->sx) p->sx[p->sxn++] = b; return 0; }
    if (!p->status) return 0;                                  /* stray data byte */
    if (p->have < 2) p->data[p->have] = b;
    p->have++;
    if (p->have < p->need) return 0;
    memset(ev, 0, sizeof *ev);
    ev->raw[0] = p->status; ev->raw[1] = p->data[0]; ev->raw[2] = p->data[1]; ev->len = 1 + p->need;
    if (p->status < 0xF0) ev->type = MIDI_EV_CHANNEL;
    else if (p->status == 0xF2) { ev->type = MIDI_EV_SONGPOS; ev->value = (p->data[0] & 0x7F) | (p->data[1] & 0x7F) << 7; }
    else ev->type = MIDI_EV_OTHER;
    p->have = 0;
    if (p->status >= 0xF0) p->status = 0;                      /* system common: no running status */
    return 1;
}
#endif
