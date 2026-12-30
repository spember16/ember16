// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
/* [fxframe] OUR 1.62/1.63 insert REVERB DSP (our djs_reverb.c, our own C code: Dattorro's published
 * 1997 plate with our hardening; no Pioneer code). Included inside a C++ namespace by fx/ours/Reverb.h. Changes for the
 * app: the idle gate counts samples (LOW_BLOCKS*64) since the host hands 1..256-frame pieces; `stale` is never
 * incremented here (the app host keeps rendering a slot while it is committed, so the stale clear never fires).
 * PROVENANCE NOTE: DJS_REVERB_PORT.md describes a libmods-derived design (comb tables 211/157/563.., 3.1/5.3 ms..);
 * this file holds none of those tables: it is the plain Dattorro plate (public constants). */
/* djs_reverb.c — Dattorro plate reverb (the DJS-style plate) for the SP-16 mod.
 *
 * Faithful Dattorro (1997 "Effect Design Pt.1") figure-8 plate: input bandwidth LP + 4 series
 * input-diffusion allpasses, a figure-8 tank (per branch: modulated decay-diffusion allpass ->
 * delay -> damping LP -> decay-diffusion allpass -> delay, cross-fed), and Dattorro's decorrelated
 * 7-tap stereo output network (this is what gives a lush, non-cancelling stereo tail).
 *
 * Self-contained: no libm, no externals, fully position-independent (all state in the struct,
 * constants assigned as immediates). API: rv_init / rv_params / rv_set / rv_decay / rv_process.
 * Lengths are Dattorro's 29761 Hz values scaled to fs. Circular buffers are power-of-two (mask).
 *
 * Hardening (2026-10-26, after jpanneton's DJS-1000 reverb-v2 notes):
 *  - Mix law: out = dry*(1-mix) + wet*mix, written in place. The firmware adds nothing on top (IPB
 *    forces the insert crossfader to mode 0 and the effect's tail flag to 0, so EffectBase_processBlock
 *    calls the render in place and never runs the stock wet-gain mixer). MIX and DECAY are ramped
 *    across each block (no zipper / step-lock clicks).
 *  - Idle gate: input below SIL_IN for 0.5 s and wet below SIL_TAIL for 8 blocks -> clear the state and
 *    sleep (output = dry*(1-mix), no tank work) until the input comes back.
 *  - Stale clear: `stale` (offset 0) counts blocks during which the slot was not rendered (incremented
 *    by the IPB stub); after ~0.3 s an old tail is cleared before the next render.
 *  - Low end: a ~60 Hz one-pole high-pass in each tank branch, so LF dies with the rest of the tail.
 *  - ROOM SIZE glides (slewed scale factor, fractional delay reads while moving) instead of jumping
 *    the integer delay lengths (which clicked on every knob tick).
 */

#define INAP_SZ 1024          /* input diffusers (max ~562) */
#define MAP_SZ  2048          /* modulated decay-diffusion allpass (max ~1345 + excursion) */
#define AP2_SZ  8192          /* decay-diffusion-2 allpass (room-size headroom) */
#define DLY_SZ  8192          /* tank delays (max tap ~5400) */
#define PRE_SZ  4096          /* pre-delay line (<= ~92ms @44.1k) */
#define DENORM  1e-20f

#define SIL_IN    1e-6f       /* -120 dBFS: input counts as silent */
#define SIL_TAIL  1e-6f       /* -120 dBFS: wet tail counts as gone */
#define LOW_BLOCKS 8          /* consecutive quiet-tail blocks before sleeping */
#define STALE_BLOCKS 207      /* ~0.3 s of 64-frame blocks at 44.1 kHz without a render -> clear */
#define SIZE_GLIDE (1.0f/1.5f)/* ROOM SIZE slew: full 0..1 range in ~1.5 s */

/* Audio state: everything rv_clear zeroes. */
typedef struct St {
    float pre[PRE_SZ]; int prew;
    float band;
    float ina[4][INAP_SZ]; int inaw[4];
    float map_l[MAP_SZ]; int mapw_l;
    float d1_l[DLY_SZ];  int d1w_l;
    float damp_l, hp_l;
    float ap2_l[AP2_SZ]; int ap2w_l;
    float d2_l[DLY_SZ];  int d2w_l;
    float map_r[MAP_SZ]; int mapw_r;
    float d1_r[DLY_SZ];  int d1w_r;
    float damp_r, hp_r;
    float ap2_r[AP2_SZ]; int ap2w_r;
    float d2_r[DLY_SZ];  int d2w_r;
    float tankL, tankR;       /* cross-feed state (end-of-branch outputs) */
} St;

typedef struct Reverb {
    int   stale;              /* MUST stay at offset 0: blocks without a render (IPB stub increments) */
    int   asleep, quiet, lowtail;
    float fs, size, mix, decay;
    float damping, tone, predelay;   /* DJS plate knobs 0..1 (DAMPING / TONE / PRE DELAY) */
    float dampc;              /* tank damping LP coef (1=bright), derived from `damping` */
    float bw;                 /* input bandwidth LP coef (near 1), derived from `tone` */
    float hpc;                /* tank high-pass coef (~60 Hz) */
    float k;                  /* fs / 29761 */
    float s_cur;              /* current (gliding) ROOM SIZE scale = k*(0.4+0.8*size_cur) */
    float mix_cur, fb_cur;    /* last block's mix / tank feedback (ramp start) */
    int   prel;
    int   inal[4]; float inag[4];
    /* integer lengths at s_cur (used while not gliding) */
    int   mapl_l, d1l_l, ap2l_l, d2l_l, mapl_r, d1l_r, ap2l_r, d2l_r;
    int   tl[7], tr[7];       /* output tap offsets L / R (scaled) */
    float lfo; float lfo_inc;
    St    st;
} Reverb;

typedef char rv_size_ok[(sizeof(Reverb) <= 0x58000) ? 1 : -1];

unsigned rv_sizeof(void){ return sizeof(Reverb); }

static int scl(float k, int v, int cap){ int t=(int)(k*v+0.5f); if(t<1)t=1; if(t>=cap)t=cap-1; return t; }

/* Dattorro base lengths (29761 Hz) of the size-scaled lines + output taps. Assigned as immediates. */
#define B_MAPL 672
#define B_MAPR 908
#define B_D1L  4453
#define B_D1R  4217
#define B_AP2L 1800
#define B_AP2R 2656
#define B_D2L  3720
#define B_D2R  3163

static inline __attribute__((always_inline)) void tap_bases(int* TL, int* TR)
{
    TL[0]=266; TL[1]=2974; TL[2]=1913; TL[3]=1996; TL[4]=1990; TL[5]=187;  TL[6]=1066;
    TR[0]=353; TR[1]=3627; TR[2]=1228; TR[3]=2673; TR[4]=2111; TR[5]=335;  TR[6]=121;
}

/* integer lengths at scale s */
static inline __attribute__((always_inline)) void set_lengths(Reverb* r, float s)
{
    r->mapl_l=scl(s,B_MAPL,MAP_SZ);  r->mapl_r=scl(s,B_MAPR,MAP_SZ);
    r->d1l_l =scl(s,B_D1L,DLY_SZ);   r->d1l_r =scl(s,B_D1R,DLY_SZ);
    r->ap2l_l=scl(s,B_AP2L,AP2_SZ);  r->ap2l_r=scl(s,B_AP2R,AP2_SZ);
    r->d2l_l =scl(s,B_D2L,DLY_SZ);   r->d2l_r =scl(s,B_D2R,DLY_SZ);
    int TL[7], TR[7]; tap_bases(TL, TR);
    for(int i=0;i<7;i++){ r->tl[i]=scl(s,TL[i],DLY_SZ); r->tr[i]=scl(s,TR[i],DLY_SZ); }
}

static void rv_tune(Reverb* r)
{
    float k = r->k;
    /* input diffusers (Dattorro): 142,107,379,277 ; coeffs 0.75,0.75,0.625,0.625 (size-independent) */
    r->inal[0]=scl(k,142,INAP_SZ); r->inal[1]=scl(k,107,INAP_SZ);
    r->inal[2]=scl(k,379,INAP_SZ); r->inal[3]=scl(k,277,INAP_SZ);
    r->inag[0]=0.75f; r->inag[1]=0.75f; r->inag[2]=0.625f; r->inag[3]=0.625f;
    r->lfo_inc = 1.0f / r->fs;               /* ~1 Hz modulation */
    /* DAMPING -> tank damping LP coef (1=bright/no loss .. 0.1=dark) */
    r->dampc = 1.0f - 0.9f*r->damping;
    /* TONE -> input bandwidth LP coef (0.15=dark .. 1.0=bright) */
    r->bw = 0.15f + 0.85f*r->tone;
    /* PRE DELAY -> samples (0..~80ms) */
    { int p=(int)(r->predelay * 0.08f * r->fs); if(p<0)p=0; if(p>=PRE_SZ)p=PRE_SZ-1; r->prel=p; }
    /* ROOM SIZE: lengths follow s_cur, which glides toward k*(0.4+0.8*size) in rv_process. */
}

/* Zero the audio state (word loop; the asm barrier keeps clang from turning it into a memset call). */
static inline __attribute__((always_inline)) void rv_clear(Reverb* r)
{
    unsigned* p=(unsigned*)&r->st; unsigned n=sizeof(St)/4;
    for(unsigned i=0;i<n;i++){ p[i]=0; __asm__ volatile("" ::: "memory"); }
}

/* [stopkill] rv_init; zero = 0: the struct is already zero (ALL SOUND OFF cleared it in steps) */
void rv_init_n(Reverb* r, float fs, int zero)
{
    if (fs < 22050.f || fs > 96256.f) fs = 44100.f;
    unsigned* p=(unsigned*)r;
    if (zero) for(unsigned i=0;i<sizeof(Reverb)/4;i++){ p[i]=0; __asm__ volatile("" ::: "memory"); }
    r->fs=fs; r->size=0.5f; r->mix=0.5f; r->decay=0.5f;
    r->damping=0.3f; r->tone=0.8f; r->predelay=0.0f;   /* DJS plate knob defaults */
    r->k = fs * (1.f/29761.f);
    r->hpc = 6.2831853f * 60.f / fs;          /* one-pole HP corner ~60 Hz */
    r->s_cur = r->k*(0.4f + 0.8f*r->size);
    r->mix_cur = -1.f;                        /* first block: no ramp (snap to the knobs) */
    set_lengths(r, r->s_cur);
    rv_tune(r);
}
void rv_init(Reverb* r, float fs) { rv_init_n(r, fs, 1); }

static float clamp01(float v){ if(v<0.f)v=0.f; if(v>1.f)v=1.f; return v; }

/* The six DJS plate knobs, 0..1 each (called every block by rv_render). */
void rv_params(Reverb* r, float predelay, float size, float decay, float damping, float tone, float mix)
{
    r->predelay=clamp01(predelay); r->size=clamp01(size); r->decay=clamp01(decay);
    r->damping=clamp01(damping);   r->tone=clamp01(tone); r->mix=clamp01(mix);
    rv_tune(r);
}

void rv_set(Reverb* r, float size, float mix)
{
    r->size=clamp01(size); r->mix=clamp01(mix); rv_tune(r);
}
void rv_decay(Reverb* r, float decay)
{
    r->decay=clamp01(decay); rv_tune(r);
}

/* Schroeder allpass on a power-of-two circular buffer, integer length (len < sz). */
static inline float ap(float* buf, int* w, int len, int mask, float g, float in)
{
    float bo = buf[(*w - len) & mask];
    float v = in - g*bo;
    buf[*w] = v;
    *w = (*w + 1) & mask;
    return bo + g*v;
}
/* fractional read `len` samples behind write index w (linear interpolation) */
static inline float rdf(const float* buf, int w, float len, int mask)
{
    int i=(int)len; float f=len-(float)i;
    float a=buf[(w - i) & mask], b=buf[(w - i - 1) & mask];
    return a + f*(b - a);
}
/* allpass with a fractional length */
static inline float apf(float* buf, int* w, float len, int mask, float g, float in)
{
    float bo = rdf(buf, *w, len, mask);
    float v = in - g*bo;
    buf[*w] = v;
    *w = (*w + 1) & mask;
    return bo + g*v;
}
static inline float tapr(const float* buf, int w, int off, int mask){ return buf[(w - off) & mask]; }
static inline float fabs_(float v){ return v<0.f ? -v : v; }

#ifndef RV_WETONLY
#include "plate_block.inc"
#endif

void rv_process(Reverb* r, const float* inL, const float* inR, float* outL, float* outR, int n)
{
#ifdef RV_PROBE
    { float inc=200.f/r->fs; for(int s=0;s<n;s++){ r->tone+=inc; if(r->tone>=1.f)r->tone-=1.f;
        float v=0.3f*(2.f*r->tone-1.f); outL[s]=v; outR[s]=v;} return; }
#endif
    if (n <= 0) return;
    St* t = &r->st;
    /* stale tail (slot not rendered for ~0.3 s): drop it before it comes back */
    if (r->stale > STALE_BLOCKS) { rv_clear(r); r->asleep = 0; r->quiet = 0; r->lowtail = 0; }
    r->stale = 0;

    float pin = 0.f;
    for (int s=0;s<n;s++){ float a=fabs_(inL[s]), b=fabs_(inR[s]); if(a>pin)pin=a; if(b>pin)pin=b; }

    float mix1 = r->mix, fb1 = 0.25f + 0.70f*r->decay;     /* tank feedback 0.25..0.95 */
    float inv_n = 1.f/(float)n;
    if (r->mix_cur < 0.f) { r->mix_cur = mix1; r->fb_cur = fb1; }
    float mix = r->mix_cur, dmix = (mix1 - mix)*inv_n;
    float fb = r->fb_cur,  dfb  = (fb1 - fb)*inv_n;
    r->mix_cur = mix1; r->fb_cur = fb1;

    if (r->asleep) {
        if (pin < SIL_IN) {                      /* still silent: dry*(1-mix), no tank work */
            for (int s=0;s<n;s++){ float d=1.f-mix; outL[s]=d*inL[s]; outR[s]=d*inR[s]; mix+=dmix; }
            return;
        }
        r->asleep = 0; r->quiet = 0; r->lowtail = 0;
    }

    /* ROOM SIZE glide: s ramps linearly across the block toward the target, at most SIZE_GLIDE/s */
    float s_tgt = r->k*(0.4f + 0.8f*r->size);
    float s0 = r->s_cur, smax = r->k*0.8f*SIZE_GLIDE*(float)n/r->fs, s1 = s_tgt;
    if (s1 > s0 + smax) s1 = s0 + smax;
    if (s1 < s0 - smax) s1 = s0 - smax;
    int mv = (s1 != s0);
    float sc = s0, ds = (s1 - s0)*inv_n;
    r->s_cur = s1;
    int TL[7], TR[7]; tap_bases(TL, TR);

    float dampc=r->dampc, bw=r->bw, hpc=r->hpc;
    float pwet = 0.f;
    int s = 0;
#ifndef RV_WETONLY
#ifndef RV_SCALAR
    if (! mv && rv_blockable(r))                 /* [optaudio] the size stands still: block by block, the same bits */
        for (; s < n;) { const int m = n - s < RV_B ? n - s : RV_B; pwet = rv_block(r, inL + s, inR + s, outL + s, outR + s, m, &mix, dmix, &fb, dfb, pwet); s += m; }
#endif
#endif
    for (;s<n;s++){
        float xl=inL[s], xr=inR[s];
        float in=0.5f*(xl+xr);
        /* PRE DELAY: delay the reverb feed (dry path xl/xr is untouched) */
        t->pre[t->prew]=in; in=t->pre[(t->prew - r->prel)&(PRE_SZ-1)];
        t->prew=(t->prew+1)&(PRE_SZ-1);
        /* input bandwidth LP (bright) + 4 series diffusers */
        t->band += bw*(in - t->band);
        float x=t->band;
        x = ap(t->ina[0], &t->inaw[0], r->inal[0], INAP_SZ-1, r->inag[0], x);
        x = ap(t->ina[1], &t->inaw[1], r->inal[1], INAP_SZ-1, r->inag[1], x);
        x = ap(t->ina[2], &t->inaw[2], r->inal[2], INAP_SZ-1, r->inag[2], x);
        x = ap(t->ina[3], &t->inaw[3], r->inal[3], INAP_SZ-1, r->inag[3], x);

        /* LFO (triangle) for the modulated allpasses */
        r->lfo += r->lfo_inc; if(r->lfo>=1.f) r->lfo-=1.f;
        float tri = r->lfo<0.5f ? (4.f*r->lfo-1.f) : (3.f-4.f*r->lfo);
        int exc = (int)(16.f*tri);               /* +-16 sample excursion */
        if (mv) sc += ds;

        /* LEFT branch (fed by input + fb*rightTank) */
        float lin = x + t->tankR*fb, e1l, e2l, dl;
        if (mv) {
            float len=sc*B_MAPL+(float)exc; if(len<1.f)len=1.f;
            lin = apf(t->map_l, &t->mapw_l, len, MAP_SZ-1, 0.7f, lin);
            t->d1_l[t->d1w_l]=lin; e1l=rdf(t->d1_l, t->d1w_l, sc*B_D1L, DLY_SZ-1);
        } else {
            int len=r->mapl_l+exc; if(len<1)len=1; if(len>=MAP_SZ)len=MAP_SZ-1;
            lin = ap(t->map_l, &t->mapw_l, len, MAP_SZ-1, 0.7f, lin);
            t->d1_l[t->d1w_l]=lin; e1l=t->d1_l[(t->d1w_l - r->d1l_l)&(DLY_SZ-1)];
        }
        int d1w_l_saved=t->d1w_l; t->d1w_l=(t->d1w_l+1)&(DLY_SZ-1);
        t->damp_l += dampc*(e1l - t->damp_l);
        t->hp_l   += hpc*(t->damp_l - t->hp_l);           /* LF follower -> subtract = 60 Hz HP */
        dl = (t->damp_l - t->hp_l)*fb;
        if (mv) {
            dl = apf(t->ap2_l, &t->ap2w_l, sc*B_AP2L, AP2_SZ-1, 0.5f, dl);
            t->d2_l[t->d2w_l]=dl; e2l=rdf(t->d2_l, t->d2w_l, sc*B_D2L, DLY_SZ-1);
        } else {
            dl = ap(t->ap2_l, &t->ap2w_l, r->ap2l_l, AP2_SZ-1, 0.5f, dl);
            t->d2_l[t->d2w_l]=dl; e2l=t->d2_l[(t->d2w_l - r->d2l_l)&(DLY_SZ-1)];
        }
        int d2w_l_saved=t->d2w_l; t->d2w_l=(t->d2w_l+1)&(DLY_SZ-1);

        /* RIGHT branch (fed by input + fb*leftTank) */
        float rin = x + t->tankL*fb, e1r, e2r, dr;
        if (mv) {
            float len=sc*B_MAPR+(float)exc; if(len<1.f)len=1.f;
            rin = apf(t->map_r, &t->mapw_r, len, MAP_SZ-1, 0.7f, rin);
            t->d1_r[t->d1w_r]=rin; e1r=rdf(t->d1_r, t->d1w_r, sc*B_D1R, DLY_SZ-1);
        } else {
            int len=r->mapl_r+exc; if(len<1)len=1; if(len>=MAP_SZ)len=MAP_SZ-1;
            rin = ap(t->map_r, &t->mapw_r, len, MAP_SZ-1, 0.7f, rin);
            t->d1_r[t->d1w_r]=rin; e1r=t->d1_r[(t->d1w_r - r->d1l_r)&(DLY_SZ-1)];
        }
        int d1w_r_saved=t->d1w_r; t->d1w_r=(t->d1w_r+1)&(DLY_SZ-1);
        t->damp_r += dampc*(e1r - t->damp_r);
        t->hp_r   += hpc*(t->damp_r - t->hp_r);
        dr = (t->damp_r - t->hp_r)*fb;
        if (mv) {
            dr = apf(t->ap2_r, &t->ap2w_r, sc*B_AP2R, AP2_SZ-1, 0.5f, dr);
            t->d2_r[t->d2w_r]=dr; e2r=rdf(t->d2_r, t->d2w_r, sc*B_D2R, DLY_SZ-1);
        } else {
            dr = ap(t->ap2_r, &t->ap2w_r, r->ap2l_r, AP2_SZ-1, 0.5f, dr);
            t->d2_r[t->d2w_r]=dr; e2r=t->d2_r[(t->d2w_r - r->d2l_r)&(DLY_SZ-1)];
        }
        int d2w_r_saved=t->d2w_r; t->d2w_r=(t->d2w_r+1)&(DLY_SZ-1);

        t->tankL = e2l + DENORM; t->tankR = e2r + DENORM;

        /* Dattorro decorrelated output taps */
        int M=DLY_SZ-1, A=AP2_SZ-1;
        float yl, yr;
        if (mv) {
            yl = rdf(t->d1_r,d1w_r_saved,sc*TL[0],M) + rdf(t->d1_r,d1w_r_saved,sc*TL[1],M)
               - rdf(t->ap2_r,t->ap2w_r,sc*TL[2],A)  + rdf(t->d2_r,d2w_r_saved,sc*TL[3],M)
               - rdf(t->d1_l,d1w_l_saved,sc*TL[4],M) - rdf(t->ap2_l,t->ap2w_l,sc*TL[5],A)
               - rdf(t->d2_l,d2w_l_saved,sc*TL[6],M);
            yr = rdf(t->d1_l,d1w_l_saved,sc*TR[0],M) + rdf(t->d1_l,d1w_l_saved,sc*TR[1],M)
               - rdf(t->ap2_l,t->ap2w_l,sc*TR[2],A)  + rdf(t->d2_l,d2w_l_saved,sc*TR[3],M)
               - rdf(t->d1_r,d1w_r_saved,sc*TR[4],M) - rdf(t->ap2_r,t->ap2w_r,sc*TR[5],A)
               - rdf(t->d2_r,d2w_r_saved,sc*TR[6],M);
        } else {
            yl = tapr(t->d1_r,d1w_r_saved,r->tl[0],M) + tapr(t->d1_r,d1w_r_saved,r->tl[1],M)
               - tapr(t->ap2_r,t->ap2w_r,r->tl[2],A)  + tapr(t->d2_r,d2w_r_saved,r->tl[3],M)
               - tapr(t->d1_l,d1w_l_saved,r->tl[4],M) - tapr(t->ap2_l,t->ap2w_l,r->tl[5],A)
               - tapr(t->d2_l,d2w_l_saved,r->tl[6],M);
            yr = tapr(t->d1_l,d1w_l_saved,r->tr[0],M) + tapr(t->d1_l,d1w_l_saved,r->tr[1],M)
               - tapr(t->ap2_l,t->ap2w_l,r->tr[2],A)  + tapr(t->d2_l,d2w_l_saved,r->tr[3],M)
               - tapr(t->d1_r,d1w_r_saved,r->tr[4],M) - tapr(t->ap2_r,t->ap2w_r,r->tr[5],A)
               - tapr(t->d2_r,d2w_r_saved,r->tr[6],M);
        }
        yl*=0.6f; yr*=0.6f;
        { float a=fabs_(yl), b=fabs_(yr); if(a>pwet)pwet=a; if(b>pwet)pwet=b; }
#ifdef RV_WETONLY
        outL[s]=1.6f*yl;
        outR[s]=1.6f*yr;
#else
        float d=1.f-mix;
        outL[s]=d*xl + mix*yl;
        outR[s]=d*xr + mix*yr;
#endif
        mix += dmix; fb += dfb;
    }
    if (mv) set_lengths(r, s1);                  /* integer lengths for when the glide stops */

    /* idle gate: 0.5 s of silent input and a tail under -120 dBFS for LOW_BLOCKS blocks -> sleep */
    if (pin < SIL_IN) { if (r->quiet < 0x40000000) r->quiet += n; } else r->quiet = 0;
    if (r->quiet >= (int)(0.5f*r->fs) && pwet < SIL_TAIL) r->lowtail += n; else r->lowtail = 0;
    if (r->lowtail >= LOW_BLOCKS*64) { rv_clear(r); r->asleep = 1; r->lowtail = 0; }
}
