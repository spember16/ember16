/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [plat] mainline (Linux 6.12) backend of plat_audio.h. Checked on the unit on 6.12 (2026-12-17): the cards have the
 * stock ids, so the PCM names are the stock ones and are opened by card id (card numbers can change between boots):
 *   ak4458audio dev 0: S16_LE, 16 ch, 44.1 kHz (MasterOut) - the same 16-slot layout as stock
 *   ak4452audio dev 0: HeadphoneOut + Input, dev 1: Send + Return; S24_LE, 2 ch
 * SSI3 (dev 1) needs SSI2 (dev 0) running: the open order (MAIN, PHONES, then the loop) already does dev 0 first.
 * The aux streams start their format ladder at S24_LE (the codec's format; newkernel's runbook forbids S32_LE as a
 * container on these SSIs: ERR-04), where stock asked FLOAT_LE first.
 * NOT CHANGED, to decide on the unit: the close order. EMBER16 closes LINE IN, MAIN, PHONES, loop out, loop in (as on
 * stock); newkernel's RED-09 rule wants slave-first (loop in, loop out, LINE IN, PHONES, MAIN). Polarity / word
 * order / slot map against stock: the audio fidelity gate (docs/audio-fidelity/). */
#ifndef SP16_PLAT_AUDIO_MAINLINE_H
#define SP16_PLAT_AUDIO_MAINLINE_H

#define PLAT_PCM_MAIN "hw:ak4458audio,0"
#define PLAT_PCM_PHONES "hw:ak4452audio,0"
#define PLAT_PCM_LINE_IN "hw:ak4452audio,0"
#define PLAT_PCM_LOOP "hw:ak4452audio,1"
#define PLAT_AUDIO_CARD_MAIN "ak4458"
#define PLAT_AUDIO_CARD_AUX "ak4452"
#define PLAT_AUDIO_AUX_FMT_FIRST 2                /* S24_LE, then S16_LE */

#endif
