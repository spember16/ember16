// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
/* [silent] A stream that says it runs but does not move: after the sound mover (SDMA) was restarted, PHONES and the
 * filter loop stayed "ok" for ever, full (every period skipped) or empty (every read EAGAIN), and nobody reopened them.
 * Counted per block of the main out, so a main out that stands still counts nothing. 1 = give it up, reopen it. */
#ifndef AUXSTILL_H
#define AUXSTILL_H
#define AUXSTILL_FRAMES 22050                               /* 0.5 s: a healthy stream never skips two periods in a row */
static inline int aux_still(long *cnt, int moved, int n)
{
    if (moved) { *cnt = 0; return 0; }
    *cnt += n;
    if (*cnt < AUXSTILL_FRAMES) return 0;
    *cnt = 0;
    return 1;
}
#endif
