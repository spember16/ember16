/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [system] UTILITY > SCREEN > TOUCH PANEL CALIBRATION, stock's TouchPanelCalibrationView (measured in the emulator 2026-11-26):
 * white screen (last pixel row black), "TOUCH PANEL CALIBRATION" in black centred at y 240, one target at a time:
 * a 44x44 black square with a 2 px white cross through its centre; centres (40,29) (760,29) (40,434) (760,434). */
#ifndef TOUCHCAL_H
#define TOUCHCAL_H
#include "sp16.h"
extern const int TOUCHCAL_TARGET[4][2];
void touchcal_walk(int target, int retry, emit_fn emit, void *ectx);   /* target 0..3; retry: show the try-again line */
#endif
