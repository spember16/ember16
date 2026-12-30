/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [pretest] Frame timing for the hardware test: per page, how long a frame takes to PAINT (our walkers + the
 * rasteriser) and to PRESENT (getting the pixels to the screen), as avg / p95 / max over 5 s windows.
 *
 * One API for both draw paths, UI thread only (no locks, no allocation):
 *   CPU path (JUCE software renderer, Shell): ft_paint_begin / ft_paint_end around Shell::paint; the present is the
 *     rest of JUCE's repaint (its 16-bit convert + XPutImage), timed by calling the peer's performAnyPendingRepaintsNow
 *     from a VBlank listener and ending with ft_present_end (the present then starts at the paint's end by itself).
 *   GPU path: ft_backend("gpu") once, then ft_paint_begin / ft_paint_end around the draw-op encoding and
 *     ft_present_begin / ft_present_end around the swap / flip (an explicit present_begin overrides the implicit one).
 * ft_report() once per UI tick: when 5 s have passed it writes the window's line and starts a new window. */
#ifndef SP16_FRAMETIME_H
#define SP16_FRAMETIME_H
#ifdef __cplusplus
extern "C" {
#endif

void ft_backend(const char *name);              /* "cpu" (default) / "gpu": shown in the line */
void ft_page_name(int page, const char *name);  /* a page id's name for the line (pointer kept: a static string) */
void ft_paint_begin(int page);                  /* page = the shown page's id (any int < 256) */
void ft_paint_end(void);                        /* also starts the present clock (CPU path) */
void ft_present_begin(void);
void ft_present_end(void);                      /* no paint since the last present: ignored */
int ft_present_pending(void);
int ft_busy_tag(void);                          /* [unitfix] page | 0x100 painting | 0x200 present pending (any thread) */
/* now = seconds (monotonic); 1 = a 5 s window closed and `buf` holds its line ("frame cpu 5.0s: HOME n 52 paint
 * avg/p95/max 1.20/3.10/5.00 ms present 0.80/1.20/2.00 ms; ..."), else 0. No paints in the window: "idle". */
int ft_report(double now, char *buf, int len);
double ft_now(void);                            /* monotonic seconds */
/* test hook: record one frame with given durations (ms) */
void ft_record(int page, double paint_ms, double present_ms);

#ifdef __cplusplus
}
#endif
#endif
