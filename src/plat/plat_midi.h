/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [plat] MIDI hardware (sp16_hal_midi.h). MIDI itself goes through the ALSA sequencer on every backend
 * (src/midi_in.c, src/midi_out.c); what is board-specific is gathered here:
 *   PLAT_MIDI_CLIENT_DIN / _USB  the seq client numbers of the SP-16's own DIN port and USB-B (gadget) port, used only
 *                                after the name test (src/midi_in.c midi_kind_of); -1 = not known by number
 *   plat_midi_set_through()      the DIN hardware THRU (MIDI OUT MODE (DIN) THRU (MIDI IN)); 0 = done, -1 = failed
 *   PLAT_MIDI_THROUGH_NAME       what the log names when it fails
 *   PLAT_USB_GADGET_MASS_STORAGE / _MIDI   the shell commands that switch the USB-B gadget (UTILITY > SYSTEM > USB MASS STORAGE)
 * See src/plat/plat.h for the backend switch. */
#ifndef SP16_PLAT_MIDI_H
#define SP16_PLAT_MIDI_H
#include "plat.h"

static inline int plat_midi_set_through(int on);

#if SP16_PLAT_STOCK
#include "stock/plat_midi_stock.h"
#else
#include "mainline/plat_midi_mainline.h"
#endif
#endif
