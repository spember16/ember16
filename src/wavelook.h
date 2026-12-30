/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [wavelook] WAVEFORM STYLE: STOCK (stock 1.60's one-colour peak columns) or TWO TONE (our 1.63 line's approved
 * "style A": out/165 gfxd.c, the user's pick of 2026-11-22). TWO TONE per column of a lane:
 *   - the peak envelope (min .. max of the column's frames, each column overlapping its right neighbour by 2 frames
 *     so the shape stays connected) in the track colour x 0.55 (the dark tone);
 *   - the loudness (RMS of the same frames) as a band +-RMS about the lane centre, clipped to the envelope, in
 *     min(track colour x 1.25 + 0.12, 1) (the bright tone); it fades in from 4 to 16 frames a column;
 *   - below 4 frames a column (deep zoom) the linearly interpolated curve itself, all in the bright tone;
 *   - never thinner than a minimum line (detail 0.012, overview 0.03, thumbnail 0.04 of the half lane);
 *   - vertical coverage antialiasing (fractional top / bottom rows), no horizontal blur.
 * Exact at every zoom from a min / max / sum-of-squares pyramid of 64-frame blocks (wpyr_*), built off the UI thread
 * (juce/app/WaveLook.h); no decode per frame. The lane is rasterised once per change into a fixed-size picture
 * (wl_strip) that both draw paths show as an OP_IMAGE: the CPU canvas / JUCE and the GPU draw the same pixels; the
 * stock overlays (grid, loop, grey-down, region frame, S / L / E, playhead) stay ops drawn on top. */
#ifndef WAVELOOK_H
#define WAVELOOK_H
#include <stdint.h>
#include "sp16.h"

enum { WL_STOCK = 0, WL_TWO_TONE, WL_3BAND, WL_OUTLINE, WL_BARS, WL_GLOW, WL_HEAT, WL_COUNT };
/* [wavestyles] user 2026-12-27 "more options for the waveform". All are drawn from TWO TONE's columns (same peaks, same
 * loudness, same repaint gate); only raster() differs:
 *   3 BAND   bass blue, middle amber, treble white, mixed per column (wpyr_add_bands; until they are there: TWO TONE)
 *   OUTLINE  the edge of the peaks as a line, a faint fill
 *   BARS     bars of 3 px with a gap (not at deep zoom, where the exact curve counts)
 *   GLOW     bright in the middle, darker towards the peaks
 *   HEAT     quiet parts dark, loud parts bright to white */
#if defined(__GNUC__)
__attribute__((weak)) int wavelook_look = WL_TWO_TONE;        /* the style raster() draws (weak: the header alone is enough) */
__attribute__((weak)) int wavelook_light = 0;                 /* THEME = DAY, a light ground: what goes to white elsewhere goes dark */
#endif
/* The walkers draw TWO TONE where their model's wl (= wavelook_emit) is set: the app sets it only in that style
 * (juce/app/WaveLook.h), so the walkers do not depend on wavelook.c and programs without it still link. */

#include "wavepyr.h"

/* ---- the lane picture ---- */
typedef struct { int y, h; const wl_col_t *col; float gain; } wl_lane_t;   /* y relative to the strip's top */
typedef void (*wl_emit_fn)(int slot, int x, int y, int w, int h, const wl_lane_t *lanes, int nlanes, uint32_t colour,
                           emit_fn emit, void *ectx);
/* draw (when anything changed: columns, lanes, colour) the lanes into strip `slot` (w x h, fixed per slot) and emit
 * it at x, y. colour = the track colour 0x..RRGGBB; dim = 1: the bypassed look (stock's thumbnail at 40 %). */
enum { WLS_PB_DETAIL, WLS_PB_OVER, WLS_SE_DETAIL, WLS_SE_OVER, WLS_LS_WAVE, WLS_SL_DETAIL, WLS_SL_OVER, WLS_TM_THUMB,
       WLS_TEST, WLS_N };
void wavelook_emit(int slot, int x, int y, int w, int h, const wl_lane_t *lanes, int nlanes, uint32_t colour,
                   emit_fn emit, void *ectx);
const image_t *wavelook_strip(int slot);
/* called with the strip picture after it was redrawn (the JUCE cache / GPU atlas re-reads it) */
void wavelook_set_dirty_hook(void (*fn)(void *ctx, const image_t *im), void *ctx);
/* counters for the repaint-rate log: pictures redrawn, emits */
extern unsigned wavelook_rasters, wavelook_emits;
/* the two tones of a track colour */
uint32_t wavelook_body(uint32_t colour);
uint32_t wavelook_core(uint32_t colour);
#endif
