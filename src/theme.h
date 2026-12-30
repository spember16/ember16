/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [theme] Device themes (user 2026-12-08: "themes should be always available", NIGHT dims the pad lamps).
 * A theme recolours the FINISHED frame, once: GPU mode in the shader that copies the kept frame to the window
 * (gles.c M_THEME), JUCE drawing in Shell::paint (theme_map_row). DARK (was STOCK) = no pass at all (our set as drawn).
 * The colour rule (theme_map): low-chroma "chrome" pixels (greys, stock's steel-blue accent family) are rebuilt from
 * their luma through the theme's ramp, and their steel-blue part is turned into the theme's accent; strongly coloured
 * pixels (track colours, step-lock red, meters) keep their colour (NIGHT: dimmed). The GLSL copy in gles.c must stay
 * the same maths (tools/theme_test checks the C side; the unit check is a screen read-back). Our own code. */
#ifndef SP16_THEME_H
#define SP16_THEME_H
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { THEME_DARK = 0, THEME_EMBER, THEME_NIGHT, THEME_CONTRAST, THEME_OCEAN, THEME_FOREST, THEME_ROSE, THEME_VIOLET, THEME_MONO, THEME_DAY, THEME_COUNT };
/* [ownassets] DAY is not a frame pass: it is the light palette of our own skin (src/skin.c skin_set_day, assets/
 * palette.json "day"). theme_frame_pass() = the theme recolours frames. */

typedef struct {
    float ramp[3];        /* neutral = L' * ramp */
    float low, mul, add;  /* L' = clamp(max(L * low, L * mul + add)) */
    float acc[3];         /* accent direction (unit, luma-free) the steel blue becomes */
    float lift, gain;     /* accent: L' += s * lift (s = steel-blue amount), + s * gain * acc */
    float keep;           /* the pixel's other (non steel-blue) chroma * keep */
    float dim;            /* strongly coloured pixels * dim (NIGHT) */
} theme_params_t;

void theme_set(int id);                      /* any thread; takes effect on the next frame */
int theme_get(void);
const char *theme_name(int id);              /* "DARK", "EMBER", "NIGHT", "CONTRAST", "OCEAN", "FOREST", "ROSE", "VIOLET", "MONO", "DAY"; theme_find("STOCK") = DARK */
int theme_find(const char *name);            /* -1 = unknown */
const theme_params_t *theme_params(int id);
uint32_t theme_map(uint32_t rgb);            /* 0x??RRGGBB -> 0x00RRGGBB with the current theme (DARK: unchanged) */
uint32_t theme_map_with(const theme_params_t *p, uint32_t rgb);
void theme_map_row(uint32_t *px, int n);     /* in place, keeps each pixel's top byte */
unsigned theme_generation(void);
int theme_frame_pass(int id);                /* DARK / DAY: 0, the others: 1 */             /* bumps on every theme_set that changes the theme */

#ifdef __cplusplus
}
#endif
#endif
