/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [optaudio] rv_process for a room whose size stands still: the same sums in the same order, a block of up to 64 samples a
 * stage instead of a sample at a time through every stage. That is exact because every delay in the network is longer than
 * a block (rv_blockable): what a stage reads was written before the block began. Only the three kinds of one-pole filters
 * and the ramps stay sample by sample. NEON on ARM; the C loops give the same bits (tools/plate_test.cpp). */
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#define RV_NEON 1
#else
#define RV_NEON 0
#endif
#define RV_B 64

/* ring (mask + 1 floats) -> d / s -> ring, m <= RV_B, from index `at` on */
static inline void rv_get(float* d, const float* ring, int at, int mask, int m)
{
    at &= mask;
    int a = mask + 1 - at; if (a > m) a = m;
    int i = 0;
#if RV_NEON
    for (; i + 8 <= a; i += 8) { const float32x4_t x = vld1q_f32(ring + at + i), y = vld1q_f32(ring + at + i + 4); vst1q_f32(d + i, x); vst1q_f32(d + i + 4, y); }
#endif
    for (; i < a; i++) d[i] = ring[at + i];
    for (; i < m; i++) d[i] = ring[i - a];
}
static inline void rv_put(float* ring, int at, int mask, const float* s, int m)
{
    at &= mask;
    int a = mask + 1 - at; if (a > m) a = m;
    int i = 0;
#if RV_NEON
    for (; i + 8 <= a; i += 8) { const float32x4_t x = vld1q_f32(s + i), y = vld1q_f32(s + i + 4); vst1q_f32(ring + at + i, x); vst1q_f32(ring + at + i + 4, y); }
#endif
    for (; i < a; i++) ring[at + i] = s[i];
    for (; i < m; i++) ring[i - a] = s[i];
}
/* the lines rv_get will want from `at` on, asked for early: most of this effect's time was one cache miss after the other
 * (some 30 places of 250 KB of delay lines a block) */
static inline void rv_ask(const float* ring, int at, int mask)
{
    for (int i = 0; i < RV_B; i += 8) __builtin_prefetch(ring + ((at + i) & mask));
}
/* ap() over m samples in place, len >= m; w is not moved */
static inline void rv_ap(float* ring, int w, int len, int mask, float g, float* x, int m)
{
    float bo[RV_B], v[RV_B];
    int i = 0;
    rv_get(bo, ring, w - len, mask, m);
#if RV_NEON
    for (; i + 4 <= m; i += 4) {
        const float32x4_t b = vld1q_f32(bo + i), y = vsubq_f32(vld1q_f32(x + i), vmulq_n_f32(b, g));
        vst1q_f32(v + i, y); vst1q_f32(x + i, vaddq_f32(b, vmulq_n_f32(y, g)));
    }
#endif
    for (; i < m; i++) { v[i] = x[i] - g*bo[i]; x[i] = bo[i] + g*v[i]; }
    rv_put(ring, w, mask, v, m);
}
/* d += / -= ring[w - off ..] */
static inline void rv_tap(float* d, const float* ring, int w, int off, int mask, int m, int minus)
{
    float x[RV_B]; int i = 0;
    rv_get(x, ring, w - off, mask, m);
#if RV_NEON
    if (minus) for (; i + 4 <= m; i += 4) vst1q_f32(d + i, vsubq_f32(vld1q_f32(d + i), vld1q_f32(x + i)));
    else       for (; i + 4 <= m; i += 4) vst1q_f32(d + i, vaddq_f32(vld1q_f32(d + i), vld1q_f32(x + i)));
#endif
    for (; i < m; i++) d[i] = minus ? d[i] - x[i] : d[i] + x[i];
}
static inline float rv_top(const float* x, int m, float p)
{
    for (int i = 0; i < m; i++) { const float a = fabs_(x[i]); if (a > p) p = a; }
    return p;
}
/* every delay the block path reads from is at least a block long, and no ring comes round inside one */
static int rv_blockable(const Reverb* r)
{
    int lo = r->inal[0];
    for (int i = 1; i < 4; i++) if (r->inal[i] < lo) lo = r->inal[i];
    const int d[8] = { r->mapl_l - 16, r->mapl_r - 16, r->d1l_l, r->d1l_r, r->ap2l_l, r->ap2l_r, r->d2l_l, r->d2l_r };
    for (int i = 0; i < 8; i++) if (d[i] < lo) lo = d[i];
    for (int i = 0; i < 7; i++) { if (r->tl[i] - 1 < lo) lo = r->tl[i] - 1; if (r->tr[i] - 1 < lo) lo = r->tr[i] - 1; }
    int hi = r->d1l_l;
    for (int i = 1; i < 8; i++) if (d[i] > hi) hi = d[i];
    for (int i = 0; i < 7; i++) { if (r->tl[i] > hi) hi = r->tl[i]; if (r->tr[i] > hi) hi = r->tr[i]; }
    return lo >= RV_B && hi <= DLY_SZ - RV_B && r->prel <= PRE_SZ - RV_B && r->mapl_l + 16 <= MAP_SZ - RV_B && r->mapl_r + 16 <= MAP_SZ - RV_B
        && r->inal[0] <= INAP_SZ - RV_B && r->inal[1] <= INAP_SZ - RV_B && r->inal[2] <= INAP_SZ - RV_B && r->inal[3] <= INAP_SZ - RV_B;
}
/* one tank branch: its input (diffused input + fb * the other tank) -> its three lines; e2 = its second delay's output */
static inline void rv_branch(float* map, int* mapw, int mapl, float* d1, int* d1w, int d1l, float* ap2, int* ap2w, int ap2l, float* d2, int* d2w,
                             float* damp, float* hp, float dampc, float hpc, float* in, const float* fb, const signed char* exc, int m)
{
    float e1[RV_B];
    for (int i = 0; i < m;) {                    /* the modulated allpass: runs of one excursion (it moves ~64 samples a second) */
        int j = i + 1;
        while (j < m && exc[j] == exc[i]) j++;
        rv_ap(map, *mapw + i, mapl + exc[i], MAP_SZ-1, 0.7f, in + i, j - i);
        i = j;
    }
    *mapw = (*mapw + m) & (MAP_SZ-1);
    rv_get(e1, d1, *d1w - d1l, DLY_SZ-1, m);
    rv_put(d1, *d1w, DLY_SZ-1, in, m);
    *d1w = (*d1w + m) & (DLY_SZ-1);
    float a = *damp, h = *hp;
    for (int i = 0; i < m; i++) { a += dampc*(e1[i] - a); h += hpc*(a - h); in[i] = (a - h)*fb[i]; }
    *damp = a; *hp = h;
    rv_ap(ap2, *ap2w, ap2l, AP2_SZ-1, 0.5f, in, m);
    *ap2w = (*ap2w + m) & (AP2_SZ-1);
    rv_put(d2, *d2w, DLY_SZ-1, in, m);
    *d2w = (*d2w + m) & (DLY_SZ-1);
}
/* m <= RV_B samples; mix, fb ramp on through *mix_, *fb_; returns the wet peak (from pwet) */
static float rv_block(Reverb* r, const float* inL, const float* inR, float* outL, float* outR, int m, float* mix_, float dmix, float* fb_, float dfb, float pwet)
{
    St* t = &r->st;
    float x[RV_B], fbv[RV_B], e2l[RV_B], e2r[RV_B], lin[RV_B], rin[RV_B], yl[RV_B], yr[RV_B];
    signed char exc[RV_B];
    int i = 0;
    for (int k = 0; k < 4; k++) rv_ask(t->ina[k], t->inaw[k] - r->inal[k], INAP_SZ-1);
    rv_ask(t->d2_l, t->d2w_l - r->d2l_l, DLY_SZ-1); rv_ask(t->d2_r, t->d2w_r - r->d2l_r, DLY_SZ-1);
#if RV_NEON
    for (; i + 4 <= m; i += 4) vst1q_f32(x + i, vmulq_n_f32(vaddq_f32(vld1q_f32(inL + i), vld1q_f32(inR + i)), 0.5f));
#endif
    for (; i < m; i++) x[i] = 0.5f*(inL[i] + inR[i]);
    rv_put(t->pre, t->prew, PRE_SZ-1, x, m);
    if (r->prel > 0) rv_get(x, t->pre, t->prew - r->prel, PRE_SZ-1, m);
    t->prew = (t->prew + m) & (PRE_SZ-1);
    {
        float b = t->band; const float bw = r->bw;
        for (i = 0; i < m; i++) { b += bw*(x[i] - b); x[i] = b; }
        t->band = b;
    }
    for (int k = 0; k < 4; k++) { rv_ap(t->ina[k], t->inaw[k], r->inal[k], INAP_SZ-1, r->inag[k], x, m); t->inaw[k] = (t->inaw[k] + m) & (INAP_SZ-1); }
    {
        float lfo = r->lfo, fb = *fb_; const float inc = r->lfo_inc;
        for (i = 0; i < m; i++) {
            lfo += inc; if (lfo >= 1.f) lfo -= 1.f;
            const float tri = lfo < 0.5f ? (4.f*lfo - 1.f) : (3.f - 4.f*lfo);
            exc[i] = (signed char)(int)(16.f*tri);
            fbv[i] = fb; fb += dfb;
        }
        r->lfo = lfo; *fb_ = fb;
    }
    rv_ask(t->map_l, t->mapw_l - r->mapl_l, MAP_SZ-1); rv_ask(t->d1_l, t->d1w_l - r->d1l_l, DLY_SZ-1); rv_ask(t->ap2_l, t->ap2w_l - r->ap2l_l, AP2_SZ-1);
    rv_ask(t->map_r, t->mapw_r - r->mapl_r, MAP_SZ-1); rv_ask(t->d1_r, t->d1w_r - r->d1l_r, DLY_SZ-1); rv_ask(t->ap2_r, t->ap2w_r - r->ap2l_r, AP2_SZ-1);
    /* the tanks' outputs of this block were all written before it: each branch gets the other's, one sample late */
    rv_get(e2l, t->d2_l, t->d2w_l - r->d2l_l, DLY_SZ-1, m);
    rv_get(e2r, t->d2_r, t->d2w_r - r->d2l_r, DLY_SZ-1, m);
    lin[0] = x[0] + t->tankR*fbv[0]; rin[0] = x[0] + t->tankL*fbv[0];
    for (i = 1; i < m; i++) { lin[i] = x[i] + (e2r[i-1] + DENORM)*fbv[i]; rin[i] = x[i] + (e2l[i-1] + DENORM)*fbv[i]; }
    t->tankL = e2l[m-1] + DENORM; t->tankR = e2r[m-1] + DENORM;
    const int d1l = t->d1w_l, d1r = t->d1w_r, d2l = t->d2w_l, d2r = t->d2w_r, apl = t->ap2w_l + 1, apr = t->ap2w_r + 1;   /* the taps' write heads (ap2: after its step) */
    rv_branch(t->map_l, &t->mapw_l, r->mapl_l, t->d1_l, &t->d1w_l, r->d1l_l, t->ap2_l, &t->ap2w_l, r->ap2l_l, t->d2_l, &t->d2w_l, &t->damp_l, &t->hp_l, r->dampc, r->hpc, lin, fbv, exc, m);
    rv_branch(t->map_r, &t->mapw_r, r->mapl_r, t->d1_r, &t->d1w_r, r->d1l_r, t->ap2_r, &t->ap2w_r, r->ap2l_r, t->d2_r, &t->d2w_r, &t->damp_r, &t->hp_r, r->dampc, r->hpc, rin, fbv, exc, m);
    const int M = DLY_SZ-1, A = AP2_SZ-1;
    rv_ask(t->d1_r, d1r - r->tl[0], M); rv_ask(t->d1_r, d1r - r->tl[1], M); rv_ask(t->ap2_r, apr - r->tl[2], A); rv_ask(t->d2_r, d2r - r->tl[3], M);
    rv_ask(t->d1_l, d1l - r->tl[4], M); rv_ask(t->ap2_l, apl - r->tl[5], A); rv_ask(t->d2_l, d2l - r->tl[6], M);
    rv_get(yl, t->d1_r, d1r - r->tl[0], M, m);             rv_tap(yl, t->d1_r, d1r, r->tl[1], M, m, 0);
    rv_tap(yl, t->ap2_r, apr, r->tl[2], A, m, 1);          rv_tap(yl, t->d2_r, d2r, r->tl[3], M, m, 0);
    rv_tap(yl, t->d1_l, d1l, r->tl[4], M, m, 1);           rv_tap(yl, t->ap2_l, apl, r->tl[5], A, m, 1);
    rv_tap(yl, t->d2_l, d2l, r->tl[6], M, m, 1);
    rv_ask(t->d1_l, d1l - r->tr[0], M); rv_ask(t->d1_l, d1l - r->tr[1], M); rv_ask(t->ap2_l, apl - r->tr[2], A); rv_ask(t->d2_l, d2l - r->tr[3], M);
    rv_ask(t->d1_r, d1r - r->tr[4], M); rv_ask(t->ap2_r, apr - r->tr[5], A); rv_ask(t->d2_r, d2r - r->tr[6], M);
    rv_get(yr, t->d1_l, d1l - r->tr[0], M, m);             rv_tap(yr, t->d1_l, d1l, r->tr[1], M, m, 0);
    rv_tap(yr, t->ap2_l, apl, r->tr[2], A, m, 1);          rv_tap(yr, t->d2_l, d2l, r->tr[3], M, m, 0);
    rv_tap(yr, t->d1_r, d1r, r->tr[4], M, m, 1);           rv_tap(yr, t->ap2_r, apr, r->tr[5], A, m, 1);
    rv_tap(yr, t->d2_r, d2r, r->tr[6], M, m, 1);
    float mix = *mix_;
    i = 0;
#if RV_NEON
    {
        const uint32x4_t abs = vdupq_n_u32(0x7fffffffu);
        uint32x4_t top = vreinterpretq_u32_f32(vdupq_n_f32(pwet));
        const float32x4_t one = vdupq_n_f32(1.f);
        float mv[4];
        for (; i + 4 <= m; i += 4) {
            const float32x4_t a = vmulq_n_f32(vld1q_f32(yl + i), 0.6f), b = vmulq_n_f32(vld1q_f32(yr + i), 0.6f);
            for (int j = 0; j < 4; j++) { mv[j] = mix; mix += dmix; }
            const float32x4_t w = vld1q_f32(mv), d = vsubq_f32(one, w);
            top = vmaxq_u32(top, vmaxq_u32(vandq_u32(vreinterpretq_u32_f32(a), abs), vandq_u32(vreinterpretq_u32_f32(b), abs)));
            vst1q_f32(outL + i, vaddq_f32(vmulq_f32(d, vld1q_f32(inL + i)), vmulq_f32(w, a)));
            vst1q_f32(outR + i, vaddq_f32(vmulq_f32(d, vld1q_f32(inR + i)), vmulq_f32(w, b)));
        }
        const uint32x2_t h = vpmax_u32(vget_low_u32(top), vget_high_u32(top));
        pwet = vget_lane_f32(vreinterpret_f32_u32(vpmax_u32(h, h)), 0);
    }
#endif
    for (; i < m; i++) {
        const float a = yl[i]*0.6f, b = yr[i]*0.6f, d = 1.f - mix;
        { const float p = fabs_(a), q = fabs_(b); if (p > pwet) pwet = p; if (q > pwet) pwet = q; }
        outL[i] = d*inL[i] + mix*a; outR[i] = d*inR[i] + mix*b;
        mix += dmix;
    }
    *mix_ = mix;
    return pwet;
}
