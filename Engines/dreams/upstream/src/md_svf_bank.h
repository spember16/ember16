// SPDX-License-Identifier: GPL-3.0-only
// mutable-dreams-clap (2.5.0-ember16.4, CPU): banks of stmlib::Svf band-pass modes, four modes per NEON vector,
// two vectors (eight modes) per sample loop so the A9's NEON latency is hidden. Used by the Rings / Elements
// resonators and the analog snare drum under MD_EMBER16_OPT.
//
// Exactness: each mode's arithmetic is the scalar code's, lane for lane (non-fused multiply / add / subtract in
// the same order; ARMv7 NEON vmla / vmls do not fuse and the Mac build keeps -ffp-contract=off), and each output
// sample receives the modes' contributions in the original mode order (pair accumulators), so the result equals
// the scalar path except where NEON flushes a denormal to zero. Callers may pass a reciprocal-multiplied ramp
// step instead of a division (a rounding-level change). Without NEON every function is the original scalar loop.
#ifndef MD_SVF_BANK_H
#define MD_SVF_BANK_H
#include <stddef.h>
#include "stmlib/dsp/filter.h"
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#define MD_SVF_NEON 1
#else
#define MD_SVF_NEON 0
#endif

namespace md_svf {

#if MD_SVF_NEON
struct V { float32x4_t g, r, h, s1, s2; };

static inline void load(const stmlib::Svf* f, V& v) {
  float g[4], r[4], h[4], a[4], b[4];
  for (int j = 0; j < 4; ++j) {
    g[j] = f[j].g(); r[j] = f[j].r(); h[j] = f[j].h();
    a[j] = f[j].state_1(); b[j] = f[j].state_2();
  }
  v.g = vld1q_f32(g); v.r = vld1q_f32(r); v.h = vld1q_f32(h);
  v.s1 = vld1q_f32(a); v.s2 = vld1q_f32(b);
}

static inline void store(stmlib::Svf* f, const V& v) {
  float a[4], b[4];
  vst1q_f32(a, v.s1); vst1q_f32(b, v.s2);
  for (int j = 0; j < 4; ++j) f[j].set_state(a[j], b[j]);
}

// hp = (x - r*s1 - g*s1 - s2) * h; bp = g*hp + s1; s1 = g*hp + bp; lp = g*bp + s2; s2 = g*bp + lp
static inline float32x4_t band_pass(V& v, float32x4_t x) {
  float32x4_t t = vsubq_f32(x, vmulq_f32(v.r, v.s1));
  t = vsubq_f32(t, vmulq_f32(v.g, v.s1));
  t = vsubq_f32(t, v.s2);
  const float32x4_t hp = vmulq_f32(t, v.h);
  const float32x4_t ghp = vmulq_f32(v.g, hp);
  const float32x4_t bp = vaddq_f32(ghp, v.s1);
  v.s1 = vaddq_f32(ghp, bp);
  const float32x4_t gbp = vmulq_f32(v.g, bp);
  const float32x4_t lp = vaddq_f32(gbp, v.s2);
  v.s2 = vaddq_f32(gbp, lp);
  return bp;
}

// Two groups, their operations interleaved (the A9 is in order: one chain's latency is the other's issue slots).
static inline void band_pass2(V& a, V& b, float32x4_t x, float32x4_t& pa, float32x4_t& pb) {
  float32x4_t ta = vmulq_f32(a.r, a.s1), tb = vmulq_f32(b.r, b.s1);
  const float32x4_t ua = vmulq_f32(a.g, a.s1), ub = vmulq_f32(b.g, b.s1);
  ta = vsubq_f32(x, ta); tb = vsubq_f32(x, tb);
  ta = vsubq_f32(ta, ua); tb = vsubq_f32(tb, ub);
  ta = vsubq_f32(ta, a.s2); tb = vsubq_f32(tb, b.s2);
  ta = vmulq_f32(ta, a.h); tb = vmulq_f32(tb, b.h);
  ta = vmulq_f32(a.g, ta); tb = vmulq_f32(b.g, tb);           // g*hp
  pa = vaddq_f32(ta, a.s1); pb = vaddq_f32(tb, b.s1);         // bp
  a.s1 = vaddq_f32(ta, pa); b.s1 = vaddq_f32(tb, pb);
  ta = vmulq_f32(a.g, pa); tb = vmulq_f32(b.g, pb);           // g*bp
  const float32x4_t la = vaddq_f32(ta, a.s2), lb = vaddq_f32(tb, b.s2);   // lp
  a.s2 = vaddq_f32(ta, la); b.s2 = vaddq_f32(tb, lb);
}

// gains[k] = gain after k+1 steps (gain += inc each sample, as the scalar ramps), four modes a row.
static inline void ramp4(float (*out)[4], size_t size, const float* gain, const float* inc) {
  float32x4_t g = vld1q_f32(gain);
  const float32x4_t i = vld1q_f32(inc);
  for (size_t k = 0; k < size; ++k) { g = vaddq_f32(g, i); vst1q_f32(out[k], g); }
}
#endif

// Rings: mode i adds gain_i * bp_i into out (even i) or aux (odd i); gain_i += inc_i before each sample
// (inc 0 = a fixed pickup, as Svf::ProcessAdd). out / aux are added to. size <= 64.
static inline void rings_bank(stmlib::Svf* f, int n, const float* in, float* out, float* aux,
                              size_t size, const float* gain, const float* inc) {
  int i = 0;
#if MD_SVF_NEON
  if (n >= 4) {
    float oa[128];
    for (size_t k = 0; k < size; ++k) { oa[2 * k] = out[k]; oa[2 * k + 1] = aux[k]; }
    for (; i + 8 <= n; i += 8) {
      V a, b; load(f + i, a); load(f + i + 4, b);
      float ga[64][4], gb[64][4];
      ramp4(ga, size, gain + i, inc + i); ramp4(gb, size, gain + i + 4, inc + i + 4);
      for (size_t k = 0; k < size; ++k) {
        float32x4_t pa, pb;
        band_pass2(a, b, vdupq_n_f32(in[k]), pa, pb);
        pa = vmulq_f32(vld1q_f32(ga[k]), pa); pb = vmulq_f32(vld1q_f32(gb[k]), pb);
        float32x2_t acc = vld1_f32(oa + 2 * k);
        acc = vadd_f32(acc, vget_low_f32(pa)); acc = vadd_f32(acc, vget_high_f32(pa));
        acc = vadd_f32(acc, vget_low_f32(pb)); acc = vadd_f32(acc, vget_high_f32(pb));
        vst1_f32(oa + 2 * k, acc);
      }
      store(f + i, a); store(f + i + 4, b);
    }
    for (; i + 4 <= n; i += 4) {
      V a; load(f + i, a);
      float32x4_t ga = vld1q_f32(gain + i), ia = vld1q_f32(inc + i);
      for (size_t k = 0; k < size; ++k) {
        const float32x4_t p_ = band_pass(a, vdupq_n_f32(in[k]));
        ga = vaddq_f32(ga, ia);
        const float32x4_t p = vmulq_f32(ga, p_);
        float32x2_t acc = vld1_f32(oa + 2 * k);
        acc = vadd_f32(acc, vget_low_f32(p)); acc = vadd_f32(acc, vget_high_f32(p));
        vst1_f32(oa + 2 * k, acc);
      }
      store(f + i, a);
    }
    for (size_t k = 0; k < size; ++k) { out[k] = oa[2 * k]; aux[k] = oa[2 * k + 1]; }
  }
#endif
  for (; i < n; ++i)
    f[i].ProcessBandPassAddRamp(in, (i & 1) ? aux : out, size, gain[i], inc[i]);
}

// Elements: every mode adds bp_i * cg_i into center and bp_i * sg_i into sides (cg_i += cs_i, sg_i += ss_i
// first). center / sides are SET (the first mode initialises them, as ProcessBandPassDualRamp<true>). n >= 1.
static inline void elements_bank(stmlib::Svf* f, int n, const float* in, float* center, float* sides,
                                 size_t size, const float* cg, const float* cs, const float* sg, const float* ss) {
  int i = 0;
#if MD_SVF_NEON
  if (n >= 4) {
    float cs_[128];
    for (size_t k = 0; k < 2 * size; ++k) cs_[k] = 0.f;   // 0.f + first product, as the <true> pass
    for (; i + 8 <= n; i += 8) {
      V a, b; load(f + i, a); load(f + i + 4, b);
      float ca[64][4], sa[64][4], cb[64][4], sb[64][4];
      ramp4(ca, size, cg + i, cs + i); ramp4(sa, size, sg + i, ss + i);
      ramp4(cb, size, cg + i + 4, cs + i + 4); ramp4(sb, size, sg + i + 4, ss + i + 4);
      for (size_t k = 0; k < size; ++k) {
        float32x4_t pa, pb;
        band_pass2(a, b, vdupq_n_f32(in[k]), pa, pb);
        const float32x4x2_t za = vzipq_f32(vmulq_f32(pa, vld1q_f32(ca[k])), vmulq_f32(pa, vld1q_f32(sa[k])));
        const float32x4x2_t zb = vzipq_f32(vmulq_f32(pb, vld1q_f32(cb[k])), vmulq_f32(pb, vld1q_f32(sb[k])));
        float32x2_t acc = vld1_f32(cs_ + 2 * k);
        acc = vadd_f32(acc, vget_low_f32(za.val[0])); acc = vadd_f32(acc, vget_high_f32(za.val[0]));
        acc = vadd_f32(acc, vget_low_f32(za.val[1])); acc = vadd_f32(acc, vget_high_f32(za.val[1]));
        acc = vadd_f32(acc, vget_low_f32(zb.val[0])); acc = vadd_f32(acc, vget_high_f32(zb.val[0]));
        acc = vadd_f32(acc, vget_low_f32(zb.val[1])); acc = vadd_f32(acc, vget_high_f32(zb.val[1]));
        vst1_f32(cs_ + 2 * k, acc);
      }
      store(f + i, a); store(f + i + 4, b);
    }
    for (; i + 4 <= n; i += 4) {
      V a; load(f + i, a);
      float32x4_t ca = vld1q_f32(cg + i), cia = vld1q_f32(cs + i), sa = vld1q_f32(sg + i), sia = vld1q_f32(ss + i);
      for (size_t k = 0; k < size; ++k) {
        const float32x4_t pa = band_pass(a, vdupq_n_f32(in[k]));
        ca = vaddq_f32(ca, cia); sa = vaddq_f32(sa, sia);
        const float32x4x2_t za = vzipq_f32(vmulq_f32(pa, ca), vmulq_f32(pa, sa));
        float32x2_t acc = vld1_f32(cs_ + 2 * k);
        acc = vadd_f32(acc, vget_low_f32(za.val[0])); acc = vadd_f32(acc, vget_high_f32(za.val[0]));
        acc = vadd_f32(acc, vget_low_f32(za.val[1])); acc = vadd_f32(acc, vget_high_f32(za.val[1]));
        vst1_f32(cs_ + 2 * k, acc);
      }
      store(f + i, a);
    }
    for (size_t k = 0; k < size; ++k) { center[k] = cs_[2 * k]; sides[k] = cs_[2 * k + 1]; }
  }
#endif
  for (; i < n; ++i) {
    if (i == 0) f[i].ProcessBandPassDualRamp<true>(in, center, sides, size, cg[i], cs[i], sg[i], ss[i]);
    else f[i].ProcessBandPassDualRamp<false>(in, center, sides, size, cg[i], cs[i], sg[i], ss[i]);
  }
}

// Snare: four modes with the same input x: p_j = gain_j * (bp_j + x * leak), out[k] += p_0 + p_1 + p_2 + p_3
// in that order. size <= 64.
static inline void leak_bank4(stmlib::Svf* f, const float* in, float* out, size_t size,
                              const float* gain, float leak) {
#if MD_SVF_NEON
  V a; load(f, a);
  const float32x4_t g = vld1q_f32(gain);
  float p[64][4];
  for (size_t k = 0; k < size; ++k) {
    const float32x4_t x = vdupq_n_f32(in[k]);
    const float32x4_t bp = band_pass(a, x);
    vst1q_f32(p[k], vmulq_f32(g, vaddq_f32(bp, vmulq_f32(x, vdupq_n_f32(leak)))));
  }
  store(f, a);
  for (size_t k = 0; k < size; ++k) out[k] = (((out[k] + p[k][0]) + p[k][1]) + p[k][2]) + p[k][3];
#else
  for (int i = 0; i < 4; ++i) f[i].ProcessBandPassAddLeak(in, out, size, gain[i], leak);
#endif
}

}  // namespace md_svf
#endif
