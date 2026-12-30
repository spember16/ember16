// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
/* [fxframe] OUR 1.62/1.63 TAPE ECHO DSP (our tape_echo.c, our own C code). Included inside a
 * C++ namespace by fx/ours/TapeEcho.h. Change for the app: the idle gate counts samples (LOW_BLOCKS*64). */
/* tape_echo.c — TAPE ECHO insert effect for the SP-16 mod (our own DSP, no stock/DJS code).
 *
 * One tape loop (mono record head, two playback reads for a slightly decorrelated stereo output):
 *   in -> mono -> [+ feedback] -> tape saturation -> tape (circular buffer)
 *   tape --(read at d + wow/flutter, cubic)--> TONE low-pass --> wet L / R
 *   wet L --> 100 Hz high-pass --> * FEEDBACK --> back to the record head
 * TIME changes glide (the read head slews like varispeed tape), so turning TIME repitches the
 * repeats (the dub "throw"). FEEDBACK goes past 100 %: the saturator bounds the self-oscillation.
 *
 * Knobs (all 0..1 as the firmware param objects store them):
 *   p[0] TIME   FREE: 10 ms .. 2950 ms (exponential).  SYNC: one of TE_NDIV divisions of the BPM.
 *   p[1] FEEDBACK 0 .. 110 %
 *   p[2] TONE   loop low-pass 1.5 kHz .. 12 kHz (exponential)
 *   p[3] DRIVE  saturation: loop small-signal gain stays 1, the clip point drops as DRIVE rises;
 *               the wet output gets sqrt(gain) makeup (outside the loop)
 *   p[4] FLUTTER  wow/flutter depth (slow wow + fast flutter + drift)
 *   p[5] MIX    out = dry*(1-mix) + wet*mix (same law as the insert reverb)
 *   p[6] SYNC   0 = FREE ms, 1 = SYNC divisions
 *   p[7] BPM    transport tempo (<= 0: keep the last one, default 120)
 *
 * Self-contained: no libm, no externals, no static data (all constants are immediates), so the
 * compiled .text is fully position-independent and can be dropped into the cave as a blob.
 * Same conventions as djs_reverb.c: `stale` at offset 0 (IPB increments it each block, the render
 * zeroes it; > STALE_BLOCKS clears an old tail), idle gate, per-block parameter ramps.
 *
 * API: te_init(te, fs) / te_params(te, const float p[8]) / te_process(te, L, R, n) / te_time_ms(te)
 *      te_fmt(out, k, v, sync, bpm) (knob value text)
 *      te_sizeof() (host check only).
 */

#define TAPE_SZ   131072        /* 2^17 samples = 2.97 s at 44.1 kHz (mono float) */
#define TAPE_MASK (TAPE_SZ - 1)
#define MAX_D     (TAPE_SZ - 512)  /* max read delay incl. wow excursion + interpolation */
#define TE_NDIV   14        /* 1/8 .. 4/1 beats with triplets and dotted (fx/EchoTimes.h) */
#define DENORM    1e-20f
#define SIL_IN    1e-6f         /* -120 dBFS */
#define SIL_TAIL  1e-6f
#define LOW_BLOCKS 8
#define STALE_BLOCKS 207        /* ~0.3 s of 64-frame blocks */

typedef struct TapeEcho {
    int   stale;                /* MUST stay at offset 0 (IPB increments it) */
    int   asleep, quiet, lowtail;
    int   sincew;               /* samples since something above SIL_TAIL was written to the tape */
    float fs;
    float bpm;
    /* knob values (0..1) */
    float time, fb, tone, drive, wow, mix;
    int   sync;
    /* derived */
    float d_tgt;                /* target delay (samples) */
    float d_cur;                /* gliding delay (samples) */
    float glide;                /* per-sample slew coef */
    float fb_cur, mix_cur;      /* ramp starts */
    float lp_a, hp_a;           /* one-pole coefs */
    float drv_g, drv_ig;        /* saturator pre-gain and its inverse */
    float mkup;                 /* wet makeup = sqrt(drv_g) (outside the loop: loop gain unchanged) */
    float wow_a, flut_a, drift_a;  /* modulation amplitudes (samples) */
    float wow_ph, wow_inc, flut_ph, flut_inc;
    float drift, drift_c; unsigned rng;
    float lpL, lpR, hp_x, hp_y; /* filter states */
    float div[TE_NDIV];         /* division lengths in quarter notes */
    float time_ms;              /* last computed delay time (for the readout) */
    int   w;                    /* record head */
    int   snap;                 /* next te_params jumps the read head (no glide): after init/clear/sleep */
    float tape[TAPE_SZ];
} TapeEcho;

typedef char te_size_ok[(sizeof(TapeEcho) <= 0x81000) ? 1 : -1];

unsigned te_sizeof(void) { return sizeof(TapeEcho); }

/* ---- small math (no libm) ---- */
static inline float fabs_(float x) { return x < 0.0f ? -x : x; }
static inline float clamp01(float x) { return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); }

/* 2^x for x in [0, 16): integer part by doubling, fraction by a cubic (max rel err ~1e-4) */
static float exp2_(float x)
{
    if (x < 0.0f) x = 0.0f;
    int i = (int)x;
    float f = x - (float)i;
    float r = 1.0f + f * (0.6951786f + f * (0.2261670f + f * 0.0786544f));
    while (i-- > 0) r *= 2.0f;
    return r;
}

/* sin(2*pi*ph) for ph in [0,1): parabolic approximation with one refinement (err < 0.1 %) */
static inline float sin2pi(float ph)
{
    float x = ph < 0.5f ? ph : ph - 1.0f;        /* [-0.5, 0.5) */
    float y = 8.0f * x - 16.0f * x * fabs_(x);   /* parabola */
    return y + 0.225f * (y * fabs_(y) - y);
}

/* tanh-like soft clip, |x| clamped at 3 (rational approximation, exact 1 at x=3) */
static inline float sat(float x)
{
    if (x > 3.0f) x = 3.0f; else if (x < -3.0f) x = -3.0f;
    float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

/* one-pole coefficient for cutoff fc: a = w/(1+w), w = 2*pi*fc/fs */
static inline float onepole(float fc, float fs)
{
    float w = 6.2831853f * fc / fs;
    return w / (1.0f + w);
}

static void te_clear_state(TapeEcho *t);
static void te_clear(TapeEcho *t)
{
    for (int i = 0; i < TAPE_SZ; i++) t->tape[i] = 0.0f;
    te_clear_state(t);
}
/* [stopkill] te_clear without the tape (the caller cleared it in steps) */
static void te_clear_state(TapeEcho *t)
{
    t->lpL = t->lpR = t->hp_x = t->hp_y = 0.0f;
    t->quiet = t->lowtail = 0;
    t->sincew = 0;
    t->snap = 1;
}

static inline __attribute__((always_inline)) void te_derive(TapeEcho *t)
{
    float fs = t->fs;
    float ms;
    if (t->sync) {
        int i = (int)(t->time * (float)TE_NDIV);
        if (i >= TE_NDIV) i = TE_NDIV - 1;
        ms = t->div[i] * 60000.0f / t->bpm;
    } else {
        ms = 10.0f * exp2_(t->time * 8.2046f);     /* 10 ms * 295^t */
    }
    float d = ms * 0.001f * fs;
    if (d > (float)MAX_D - t->wow_a - t->drift_a) d = (float)MAX_D - t->wow_a - t->drift_a;
    if (d < 4.0f) d = 4.0f;
    t->d_tgt = d;
    t->time_ms = d * 1000.0f / fs;

    t->lp_a = onepole(1500.0f * exp2_(3.0f * t->tone), fs);   /* 1.5 .. 12 kHz */
    float g = 1.0f + 7.0f * t->drive * t->drive;               /* 1 .. 8 */
    t->drv_g = g; t->drv_ig = 1.0f / g;
    float r = 0.5f * (1.0f + g);                               /* sqrt(g), 4 Newton steps */
    r = 0.5f * (r + g / r); r = 0.5f * (r + g / r); r = 0.5f * (r + g / r);
    t->mkup = r;
    /* wow 0.6 Hz up to 0.8 % pitch; flutter 6.5 Hz up to 0.25 %; drift ~ 0.3 % */
    float wd = t->wow;
    t->wow_a   = wd * 0.008f  * fs / (6.2831853f * 0.6f);
    t->flut_a  = wd * 0.0025f * fs / (6.2831853f * 6.5f);
    t->drift_a = wd * 0.003f  * fs / (6.2831853f * 1.5f);
}

/* [stopkill] te_init; tape = 0: the tape is already clear (ALL SOUND OFF cleared it in steps) */
void te_init_n(TapeEcho *t, float fs, int tape)
{
    t->stale = 0; t->asleep = 0; t->quiet = 0; t->lowtail = 0;
    t->fs = fs; t->bpm = 120.0f;
    t->time = 0.5f; t->fb = 0.4f; t->tone = 0.6f; t->drive = 0.3f; t->wow = 0.3f; t->mix = 0.0f;
    t->sync = 1;
    /* divisions in quarter notes (beats), ascending = fx/EchoTimes.h kTapeTimes (1.1.x's 14 lengths; the page writes them
       as fractions of a beat, tools/echotimes_test.cpp compares the two tables) */
    t->div[0] = 0.125f;       /* 1/8 */
    t->div[1] = 1.0f / 6.0f;  /* 1/6 */
    t->div[2] = 0.25f;        /* 1/4 */
    t->div[3] = 1.0f / 3.0f;  /* 1/3 */
    t->div[4] = 0.375f;       /* 3/8 */
    t->div[5] = 0.5f;         /* 1/2 */
    t->div[6] = 2.0f / 3.0f;  /* 2/3 */
    t->div[7] = 0.75f;        /* 3/4 */
    t->div[8] = 1.0f;         /* 1/1 */
    t->div[9] = 4.0f / 3.0f;  /* 4/3 */
    t->div[10] = 1.5f;        /* 3/2 */
    t->div[11] = 2.0f;        /* 2/1 */
    t->div[12] = 3.0f;        /* 3/1 */
    t->div[13] = 4.0f;        /* 4/1 */
    t->glide = 1.0f / (0.12f * fs);         /* ~120 ms slew time constant */
    t->hp_a = onepole(100.0f, fs);
    t->wow_ph = 0.0f;  t->wow_inc = 0.6f / fs;
    t->flut_ph = 0.25f; t->flut_inc = 6.5f / fs;
    t->drift = 0.0f; t->drift_c = onepole(1.5f, fs); t->rng = 0x12345678u;
    t->w = 0;
    te_derive(t);
    t->d_cur = t->d_tgt;
    t->fb_cur = t->fb * 1.1f; t->mix_cur = t->mix;
    if (tape) te_clear(t); else te_clear_state(t);
}
void te_init(TapeEcho *t, float fs) { te_init_n(t, fs, 1); }

void te_params(TapeEcho *t, const float *p)
{
    t->time = clamp01(p[0]);
    t->fb = clamp01(p[1]);
    t->tone = clamp01(p[2]);
    t->drive = clamp01(p[3]);
    t->wow = clamp01(p[4]);
    t->mix = clamp01(p[5]);
    t->sync = p[6] >= 0.5f;
    if (p[7] >= 20.0f && p[7] <= 999.0f) t->bpm = p[7];
    te_derive(t);
    if (t->snap) t->d_cur = t->d_tgt;
}

float te_time_ms(TapeEcho *t) { return t->time_ms; }

/* cubic Hermite read at fractional delay d behind the record head */
static inline float tape_read(const float *tape, int w, float d)
{
    int di = (int)d;
    float f = d - (float)di;
    int i0 = (w - di) & TAPE_MASK;           /* sample at delay di   */
    float xm1 = tape[(i0 + 1) & TAPE_MASK];  /* delay di-1 */
    float x0  = tape[i0];
    float x1  = tape[(i0 - 1) & TAPE_MASK];  /* delay di+1 */
    float x2  = tape[(i0 - 2) & TAPE_MASK];
    float c1 = 0.5f * (x1 - xm1);
    float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
    float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
    return ((c3 * f + c2) * f + c1) * f + x0;
}

/* [optaudio] te_process's sample loop in chunks of 16 (NEON): exact as long as both heads read what was on the tape before
 * the chunk (te_chunky: every delay above 20 samples; the shortest TIME is 10 ms). What feeds back on itself sample by
 * sample stays so: the glide, the phases, the drift, the one-poles, and the saturator's division (NEON has none that is exact). */
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#define TE_CHUNK 16
static inline float32x4_t te_sin4(float32x4_t ph)            /* sin2pi */
{
    const uint32x4_t up = vcgeq_u32(vreinterpretq_u32_f32(ph), vdupq_n_u32(0x3f000000u));      /* ph >= 0.5 (ph >= 0: ordered as integers) */
    const float32x4_t x = vbslq_f32(up, vsubq_f32(ph, vdupq_n_f32(1.0f)), ph);
    const float32x4_t y = vsubq_f32(vmulq_n_f32(x, 8.0f), vmulq_f32(vmulq_n_f32(x, 16.0f), vabsq_f32(x)));
    return vaddq_f32(y, vmulq_n_f32(vsubq_f32(vmulq_f32(y, vabsq_f32(y)), y), 0.225f));
}
/* tape_read for samples i .. i + 3 (record head w + i) at delays d */
static inline float32x4_t te_read4(const float *tape, int w, float32x4_t d)
{
    const int32x4_t di = vcvtq_s32_f32(d);
    const float32x4_t f = vsubq_f32(d, vcvtq_f32_s32(di));
    int32_t k[4]; float32x4_t q[4];
    vst1q_s32(k, di);
    for (int j = 0; j < 4; j++) {
        const int at = (w + j - k[j] - 2) & TAPE_MASK;                          /* delay di + 2 .. di - 1, oldest first */
        if (at <= TAPE_SZ - 4) q[j] = vld1q_f32(tape + at);
        else { const float v[4] = { tape[at], tape[(at + 1) & TAPE_MASK], tape[(at + 2) & TAPE_MASK], tape[(at + 3) & TAPE_MASK] }; q[j] = vld1q_f32(v); }
    }
    const float32x4x2_t a = vtrnq_f32(q[0], q[1]), b = vtrnq_f32(q[2], q[3]);
    const float32x4_t x2 = vcombine_f32(vget_low_f32(a.val[0]), vget_low_f32(b.val[0])), x1 = vcombine_f32(vget_low_f32(a.val[1]), vget_low_f32(b.val[1])),
                      x0 = vcombine_f32(vget_high_f32(a.val[0]), vget_high_f32(b.val[0])), xm1 = vcombine_f32(vget_high_f32(a.val[1]), vget_high_f32(b.val[1]));
    const float32x4_t c1 = vmulq_n_f32(vsubq_f32(x1, xm1), 0.5f);
    const float32x4_t c2 = vsubq_f32(vaddq_f32(vsubq_f32(xm1, vmulq_n_f32(x0, 2.5f)), vmulq_n_f32(x1, 2.0f)), vmulq_n_f32(x2, 0.5f));
    const float32x4_t c3 = vaddq_f32(vmulq_n_f32(vsubq_f32(x2, xm1), 0.5f), vmulq_n_f32(vsubq_f32(x0, x1), 1.5f));
    return vaddq_f32(vmulq_f32(vaddq_f32(vmulq_f32(vaddq_f32(vmulq_f32(c3, f), c2), f), c1), f), x0);
}
static inline int te_chunky(const TapeEcho *t)
{
    const float lo = t->d_cur < t->d_tgt ? t->d_cur : t->d_tgt;                 /* |drift| <= 1, the two sines add 0 and up */
    return lo - 4.0f*t->drift_a - 0.01f*(t->wow_a + t->flut_a) > (float)(TE_CHUNK + 4);
}
#endif

void te_process(TapeEcho *t, float *L, float *R, int n)
{
    if (n <= 0) return;
    if (t->stale > STALE_BLOCKS) { te_clear(t); t->d_cur = t->d_tgt; }
    t->stale = 0;
    if (t->snap) t->d_cur = t->d_tgt;

    float fb_t = t->fb * 1.1f, mix_t = t->mix;
    float fb0 = t->fb_cur, mix0 = t->mix_cur;
    float inv_n = 1.0f / (float)n;
    float dfb = (fb_t - fb0) * inv_n, dmix = (mix_t - mix0) * inv_n;

    /* idle gate: input level */
    float inpk = 0.0f;
    for (int i = 0; i < n; i++) { float a = fabs_(L[i]) + fabs_(R[i]); if (a > inpk) inpk = a; }
    if (inpk < SIL_IN) { if (t->quiet < 0x7fffffff) t->quiet += n; } else { t->quiet = 0; t->asleep = 0; }
    if (t->asleep) {
        for (int i = 0; i < n; i++) { float m = mix0 + dmix * (float)i; L[i] *= 1.0f - m; R[i] *= 1.0f - m; }
        t->fb_cur = fb_t; t->mix_cur = mix_t; t->d_cur = t->d_tgt;
        return;
    }

    float *tape = t->tape;
    int w = t->w;
    float d = t->d_cur, dt = t->d_tgt, gl = t->glide;
    float lpa = t->lp_a, hpa = t->hp_a, g = t->drv_g, ig = t->drv_ig, mk = t->mkup;
    float lpL = t->lpL, lpR = t->lpR, hpx = t->hp_x, hpy = t->hp_y;
    float wph = t->wow_ph, winc = t->wow_inc, fph = t->flut_ph, finc = t->flut_inc;
    float wa = t->wow_a, fa = t->flut_a, da = t->drift_a;
    float drift = t->drift, dc = t->drift_c;
    unsigned rng = t->rng;
    float wetpk = 0.0f;
    int sincew = t->sincew;

    int i = 0;
#ifdef TE_CHUNK
#ifndef TE_SCALAR
    if (te_chunky(t)) for (; i + TE_CHUNK <= n; i += TE_CHUNK) {
        enum { B = TE_CHUNK };
        float dv[B], pw[B], pq[B], pf[B], dr[B], yL[B], yR[B], hp[B], rec[B];
        int j;
        for (j = 0; j < B; j++) {
            d += (dt - d) * gl;                        dv[j] = d;
            wph += winc; if (wph >= 1.0f) wph -= 1.0f; pw[j] = wph;
            fph += finc; if (fph >= 1.0f) fph -= 1.0f; pf[j] = fph;
            { float q = wph + 0.25f; if (q >= 1.0f) q -= 1.0f; pq[j] = q; }
            rng = rng * 1664525u + 1013904223u;
            { const float noise = (float)(int)(rng >> 9) * (1.0f / 4194304.0f) - 1.0f; drift += (noise - drift) * dc; }
            dr[j] = drift;
        }
        const float32x4_t one = vdupq_n_f32(1.0f);
        for (j = 0; j < B; j += 4) {
            const float32x4_t sf = te_sin4(vld1q_f32(pf + j));
            const float32x4_t base = vaddq_f32(vld1q_f32(dv + j), vmulq_n_f32(vmulq_n_f32(vld1q_f32(dr + j), da), 4.0f));
            const float32x4_t dL = vaddq_f32(vaddq_f32(base, vmulq_n_f32(vaddq_f32(one, te_sin4(vld1q_f32(pw + j))), wa)), vmulq_n_f32(vaddq_f32(one, sf), fa));
            const float32x4_t dR = vaddq_f32(vaddq_f32(base, vmulq_n_f32(vaddq_f32(one, te_sin4(vld1q_f32(pq + j))), wa)), vmulq_n_f32(vsubq_f32(one, sf), fa));
            vst1q_f32(yL + j, te_read4(tape, w + j, dL)); vst1q_f32(yR + j, te_read4(tape, w + j, dR));
        }
        {
            float32x2_t lp = simd::pair(lpL, lpR); const float32x2_t la = vdup_n_f32(lpa), dn = vdup_n_f32(DENORM);
            simd::pairs(yL, yR, B, [&](float32x2_t y) { lp = vadd_f32(lp, vadd_f32(vmul_f32(vsub_f32(y, lp), la), dn)); return lp; });
            simd::unpair(lp, lpL, lpR);
        }
        for (j = 0; j < B; j++) { hpy = (1.0f - hpa) * (hpy + yL[j] - hpx); hpx = yL[j]; hp[j] = hpy; }
        {
            static const float kStep[4] = { 0.0f, 1.0f, 2.0f, 3.0f };
            for (j = 0; j < B; j += 4) {
                const float32x4_t at = vaddq_f32(vdupq_n_f32((float)(i + j)), vld1q_f32(kStep));
                const float32x4_t fbk = vaddq_f32(vdupq_n_f32(fb0), vmulq_n_f32(at, dfb)), m = vaddq_f32(vdupq_n_f32(mix0), vmulq_n_f32(at, dmix)), dry = vsubq_f32(one, m);
                const float32x4_t l = vld1q_f32(L + i + j), r = vld1q_f32(R + i + j);
                float32x4_t x = vmulq_n_f32(vaddq_f32(vmulq_n_f32(vaddq_f32(l, r), 0.5f), vmulq_f32(fbk, vld1q_f32(hp + j))), g);
                x = vmaxq_f32(vminq_f32(x, vdupq_n_f32(3.0f)), vdupq_n_f32(-3.0f));
                vst1q_f32(rec + j, x);
                vst1q_f32(L + i + j, vaddq_f32(vmulq_f32(l, dry), vmulq_f32(vmulq_n_f32(vld1q_f32(yL + j), mk), m)));
                vst1q_f32(R + i + j, vaddq_f32(vmulq_f32(r, dry), vmulq_f32(vmulq_n_f32(vld1q_f32(yR + j), mk), m)));
            }
        }
        for (j = 0; j < B; j++) {
            const float x = rec[j], x2 = x * x, wr = x * (27.0f + x2) / (27.0f + 9.0f * x2) * ig;
            w = (w + 1) & TAPE_MASK;
            tape[w] = wr;
            if (fabs_(wr) > SIL_TAIL) sincew = 0; else if (sincew < 0x7fffffff) sincew++;
        }
        wetpk = simd::peak(yL, B, wetpk);
    }
#endif
#endif
    for (; i < n; i++) {
        float fbk = fb0 + dfb * (float)i;
        float m = mix0 + dmix * (float)i;
        float inL = L[i], inR = R[i];

        /* modulation */
        d += (dt - d) * gl;
        wph += winc; if (wph >= 1.0f) wph -= 1.0f;
        fph += finc; if (fph >= 1.0f) fph -= 1.0f;
        rng = rng * 1664525u + 1013904223u;
        float noise = (float)(int)(rng >> 9) * (1.0f / 4194304.0f) - 1.0f;  /* [-1,1) */
        drift += (noise - drift) * dc;
        float sw = sin2pi(wph), sf = sin2pi(fph);
        float base = d + da * drift * 4.0f;
        float dL = base + wa * (1.0f + sw) + fa * (1.0f + sf);
        /* R head: wow quadrature + flutter inverted -> decorrelated, same mean delay */
        float wph2 = wph + 0.25f; if (wph2 >= 1.0f) wph2 -= 1.0f;
        float dR = base + wa * (1.0f + sin2pi(wph2)) + fa * (1.0f - sf);

        float yL = tape_read(tape, w, dL);
        float yR = tape_read(tape, w, dR);
        lpL += (yL - lpL) * lpa + DENORM;
        lpR += (yR - lpR) * lpa + DENORM;
        /* feedback path: high-pass the L playback */
        hpy = (1.0f - hpa) * (hpy + lpL - hpx);
        hpx = lpL;

        float in_m = 0.5f * (inL + inR);
        float rec = in_m + fbk * hpy;
        w = (w + 1) & TAPE_MASK;
        float wr = sat(rec * g) * ig;
        tape[w] = wr;
        if (fabs_(wr) > SIL_TAIL) sincew = 0; else if (sincew < 0x7fffffff) sincew++;

        float aL = fabs_(lpL); if (aL > wetpk) wetpk = aL;
        L[i] = inL * (1.0f - m) + lpL * mk * m;
        R[i] = inR * (1.0f - m) + lpR * mk * m;
    }

    t->w = w; t->d_cur = d; t->snap = 0;
    t->lpL = lpL; t->lpR = lpR; t->hp_x = hpx; t->hp_y = hpy;
    t->wow_ph = wph; t->flut_ph = fph; t->drift = drift; t->rng = rng;
    t->fb_cur = fb_t; t->mix_cur = mix_t;
    t->sincew = sincew;
    if (wetpk < SIL_TAIL) t->lowtail += n; else t->lowtail = 0;

    /* Sleep only when nothing audible has been written to the tape for longer than the longest read delay
       (+0.5 s): then every echo still on the tape has played out and decayed (feedback re-writes each repeat,
       which keeps the effect awake while it recirculates), and the output tail is gone too. */
    if (sincew > (int)(0.5f * t->fs + d + t->wow_a * 2.0f + t->flut_a * 2.0f + t->drift_a * 4.0f)
        && t->lowtail >= LOW_BLOCKS*64) {
        te_clear(t); t->asleep = 1; t->d_cur = t->d_tgt;   /* snap stays 1 until the next render */
    }
}

/* ---- knob value text for the FX page / parameter strip (UI thread) ----
 * te_fmt(out, k, v, sync, bpm): writes a NUL-terminated string into out (>= 8 bytes), returns its length.
 *   TIME     FREE: milliseconds (10 .. 2950)   (SYNC: TapeEcho.h tapeEchoFormat, from fx/EchoTimes.h)
 *   FEEDBACK 0 .. 110 (percent)        others: 0 .. 100
 * No tables / string literals (they would land in .rodata and need relocations): if-chains only. */
static int put_uint(char *o, int n, unsigned v)
{
    char t[10]; int k = 0;
    do { t[k++] = (char)('0' + v % 10u); v /= 10u; } while (v && k < 10);
    while (k) o[n++] = t[--k];
    return n;
}

int te_fmt(char *o, int k, float v, int sync, float bpm)
{
    (void)bpm; (void)sync;
    int n = 0;
    v = clamp01(v);
    if (k == 0) {
        n = put_uint(o, n, (unsigned)(10.0f * exp2_(v * 8.2046f) + 0.5f));
    } else if (k == 1) {
        n = put_uint(o, n, (unsigned)(v * 110.0f + 0.5f));
    } else {
        n = put_uint(o, n, (unsigned)(v * 100.0f + 0.5f));
    }
    o[n] = 0;
    return n;
}
