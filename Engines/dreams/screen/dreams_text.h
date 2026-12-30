/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
int dtext_height(int font);
int dtext_width(int font, const char *s);
/* the string's alpha (0..255) into mask (w x h, w <= maxw); returns the advance */
int dtext_mask(int font, const char *s, uint8_t *mask, int maxw, int *w, int *h);
#ifdef __cplusplus
}
#endif
