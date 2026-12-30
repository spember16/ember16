/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [optui] What a page's decide() asks about a layout part ("does its path hold /ref_1_L_100/ ?") never changes: skin_walk
 * keeps one node per part of a page (skin.c), and the answer to each such question is stored there the first time. On the
 * unit those strstr calls (with the path and picture names formatted per frame) were a third of the UI thread.
 *
 * In a decide file:  #define PM_BASE 64   (home.c: 0; its home_decide runs on the other pages' nodes, so ids 0..63 are its own)
 *                    #include "partmemo.h"
 *                    #define strstr PM_HAS     ... the decide functions (part_t *p in scope; the first argument must be
 *                                              path, p->key or p->pic, the second a literal; the result is 0 / 1) ...
 *                    #undef strstr
 * Every use in the file gets its own number (__COUNTER__); PM_CHECK() after the last one checks the range. */
#ifndef SP16_PARTMEMO_H
#define SP16_PARTMEMO_H
#include <stdlib.h>
#include <string.h>
#include "sp16.h"
#define PM_WORDS 6
struct part_memo {
    uint32_t known[PM_WORDS], val[PM_WORDS];
    int num[3]; unsigned char numok[3];                       /* PM_NUM: a number read from the path (track, strip) */
};
static inline int part_has(const part_t *p, unsigned id, const char *hay, const char *needle)
{
    struct part_memo *m = p->memo;
    const uint32_t bit = 1u << (id & 31);
    if (!m || id >= PM_WORDS * 32) return strstr(hay, needle) != NULL;
    id >>= 5;
    if (!(m->known[id] & bit)) {
        if (strstr(hay, needle)) m->val[id] |= bit;
        m->known[id] |= bit;
    }
    return (m->val[id] & bit) != 0;
}
#define PM_HAS(hay, needle) part_has(p, PM_BASE + __COUNTER__, (hay), (needle))
#define PM_CHECK(limit) enum { PM_COUNT = __COUNTER__ }; typedef char pm_range[PM_BASE + PM_COUNT <= (limit) ? 1 : -1]
static inline int ref_num(const char *path, int nth)            /* the number in the nth "/ref_<n>_" of a path, 0 = none */
{
    const char *r = strstr(path, "/ref_");
    while (r && --nth > 0) r = strstr(r + 1, "/ref_");
    return r ? atoi(r + 5) : 0;
}
/* slot 0 = home.c's track, 1 = the page's own, 2 = home.c's dock column */
#define PM_NUM(slot, expr) (p->memo ? (p->memo->numok[slot] ? p->memo->num[slot] : (p->memo->numok[slot] = 1, p->memo->num[slot] = (expr))) : (expr))
#endif
