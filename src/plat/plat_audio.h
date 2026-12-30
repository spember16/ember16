/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [plat] Audio devices (sp16_hal_audio.h). ALSA PCM is the audio API on every backend (src/audio.c); what is
 * board-specific is the device names and the order, gathered here:
 *   PLAT_PCM_MAIN      the 16 outputs: 16 interleaved S16_LE slots at 44.1 kHz (one 32-bit DAC sample = two slots,
 *                      high word first, negated: src/audio.c), opened blocking, 64-frame periods x 2
 *   PLAT_PCM_PHONES    PHONES, 2 ch playback, non-blocking (format FLOAT -> S32 -> S24 -> S16, first that opens)
 *   PLAT_PCM_LINE_IN   LINE IN, 2 ch capture (own thread)
 *   PLAT_PCM_LOOP      the analog filter loop: playback = into the filter, capture = its return (opt-in)
 *   PLAT_AUDIO_CARD_MAIN / _AUX   the card ids as /proc/asound/cards lists them (the start-up check)
 * Order (src/audio.c; kept as stock found it to be safe):
 *   open:  MAIN (audio_open) -> PHONES (before the loop: its clock) -> LOOP playback -> LOOP capture; LINE IN on its
 *          own, later (audio_capture_open, SamplingService)
 *   close: LINE IN (audio_capture_close) -> then audio_close: threads joined -> MAIN -> PHONES -> LOOP playback ->
 *          LOOP capture (juce/app/Main.cpp shutdown)
 * See src/plat/plat.h for the backend switch. */
#ifndef SP16_PLAT_AUDIO_H
#define SP16_PLAT_AUDIO_H
#include "plat.h"

#if SP16_PLAT_STOCK
#include "stock/plat_audio_stock.h"
#else
#include "mainline/plat_audio_mainline.h"
#endif
#endif
