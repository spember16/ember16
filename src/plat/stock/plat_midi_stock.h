/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [plat] stock backend of plat_midi.h: DIN = snd-din-midi (seq client 28), USB-B = g_midi2 (client 24) as seen on the
 * from src/midi_in.c, src/midi_out.c, juce/app/midi/MidiHub.h and juce/app/pages/UtilityPage.h. */
#ifndef SP16_PLAT_MIDI_STOCK_H
#define SP16_PLAT_MIDI_STOCK_H
#include <stdio.h>

#define PLAT_MIDI_CLIENT_USB 24
#define PLAT_MIDI_CLIENT_DIN 28
#define PLAT_MIDI_THROUGH_NAME "/proc/midi_through"
#define PLAT_MIDI_RAWMIDI 0                       /* [ember16-612] stock: the ALSA sequencer (src/midi_in.c, midi_out.c) */
#define PLAT_MIDI_READY_PATH "/dev/snd/seq"       /* [ember16-612] what the start-up waits look for */
#define PLAT_MIDI_READY_WHAT "ALSA sequencer /dev/snd/seq"
#define PLAT_USB_GADGET_SH "/root/pdj/usb_gadget.sh"
#define PLAT_USB_GADGET_MASS_STORAGE PLAT_USB_GADGET_SH " mass_storage probe"
#define PLAT_USB_GADGET_MIDI PLAT_USB_GADGET_SH " midi probe"

static inline int plat_midi_set_through(int on)
{
    FILE *f = fopen(PLAT_MIDI_THROUGH_NAME, "w");
    if (!f) return -1;
    fprintf(f, "%d\n", on ? 1 : 0);
    return fclose(f) == 0 ? 0 : -1;
}

#endif
