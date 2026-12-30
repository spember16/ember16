/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [plat] stock backend of plat_audio.h: AK4458 (main outs) and AK4452 (PHONES / LINE IN on device 0, the filter loop
 * on device 1). Moved unchanged from src/audio.c, src/abtap.c and juce/app/PreTest.h. */
#ifndef SP16_PLAT_AUDIO_STOCK_H
#define SP16_PLAT_AUDIO_STOCK_H

#define PLAT_PCM_MAIN "hw:ak4458audio,0"
#define PLAT_PCM_PHONES "hw:ak4452audio,0"
#define PLAT_PCM_LINE_IN "hw:ak4452audio,0"
#define PLAT_PCM_LOOP "hw:ak4452audio,1"
#define PLAT_AUDIO_CARD_MAIN "ak4458"
#define PLAT_AUDIO_CARD_AUX "ak4452"
#define PLAT_AUDIO_AUX_FMT_FIRST 0             /* [ember16-612] the aux format ladder from FLOAT_LE (JUCE's / stock's order) */

#endif
