// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [pushlook2] An insert / bus effect -> its picture on Push (push/PushPicData.h FxPic, drawn by push/PushFxPics.h): from the page model the
// SP-16's big page is drawn from (fx/FxPageModel.h fillPage), so both show the same numbers. Made again only when a value, the tempo or
// the effect changed.
#pragma once
#include "../fx/FxPageModel.h"
#include "../push/PushPicData.h"
extern "C" {
#include "../../../src/fxpage.h"
}

namespace pushfx
{
struct Memo { const fx::TypeInfo* ty = nullptr; int32_t v[fx::kMaxParams] {}; double bpm = 0; push::FxPic pic; bool ok = false; };

inline int m1000 (float v) { return (int) std::lround (1000.0f * (v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v)); }

inline bool make (push::FxPic& p, const fx::TypeInfo& ty, const int32_t* v, double bpm)
{
    using K = push::FxPic;
    static fxpage_model_t m;                                                // (UI thread; large)
    m = {};
    m.full = 1; m.big = fxvis::bigPage (ty) ? 1 : 0;
    fxvis::fillPage (m, &ty, v, nullptr, false, 0, bpm);
    std::memset (static_cast<void*> (&p), 0, sizeof p);                     // (compared bytewise)
    p.source = -1;
    std::snprintf (p.name, sizeof p.name, "%s", ty.displayName);
    if (! m.big) return false;                                              // no picture on the SP-16 either: the values as wide bars
    static const K::Kind kind[] = { K::Curve, K::Room, K::Echo, K::Tape, K::Trem, K::Pan, K::Chorus, K::Flanger, K::Phaser, K::Ring,
                                    K::Wah, K::Dist, K::Sat, K::Lofi, K::Imager, K::Comp, K::Comp, K::Limit, K::Limit, K::Trans, K::Duck };   // PIC_* order
    static_assert (sizeof kind / sizeof *kind == PIC_DUCK + 1, "a picture for every PIC_*");
    if (m.pic < 0 || m.pic > PIC_DUCK || ! m.curve_on) return false;
    p.kind = kind[m.pic];
    p.glue = m.pic == PIC_GLUE; p.maxi = m.pic == PIC_MAXI; p.soft = m.sel_c != 0; p.filter = m.pic_curve != 0;
    for (int i = 0; i < 12; ++i) p.a[i] = (int16_t) m1000 (m.pic_a[i]);
    const float hi = p.kind == K::Lofi ? 20.0f : m.curve_hi != 0.0f ? m.curve_hi : 18.0f, lo = p.kind == K::Lofi ? -40.0f : m.curve_lo != 0.0f ? m.curve_lo : -18.0f;
    const auto y = [&] (float db) { return m1000 ((db - lo) / (hi - lo)); };
    if (p.kind == K::Curve || (p.kind == K::Lofi && p.filter))
    {
        for (int i = 0; i < K::kCurve; ++i) p.curve[i] = (int16_t) y (m.curve_db[std::min (FXBIG_N - 1, i * (FXBIG_N - 1) / (K::kCurve - 1))]);
        p.zero = (int16_t) y (0.0f);
    }
    p.bands = (uint8_t) std::min (5, m.eq_nbands);
    for (int i = 0; i < p.bands; ++i)
    {
        auto& b = p.band[i]; const auto& q = m.eq_band[i];
        b.x = (int16_t) m1000 (q.freq_norm); b.y = (int16_t) (p.kind == K::Curve ? y (q.gain_db) : m1000 (q.gain_db)); b.on = q.active != 0;
        std::snprintf (b.tag, sizeof b.tag, "%s", q.tag);
    }
    p.ms = (int32_t) std::lround (m.pic_t * 1000.0f); p.ms2 = (int32_t) std::lround (m.pic_t2 * 1000.0f);
    if (p.kind == K::Duck) p.source = (int8_t) (m.src_track > 0 ? m.src_track - 1 : -1);
    return true;
}
inline bool picture (push::FxPic& out, Memo& memo, const fx::TypeInfo* ty, const int32_t* v, double bpm)
{
    if (ty == nullptr) return false;
    if (memo.ty != ty || memo.bpm != bpm || std::memcmp (memo.v, v, sizeof memo.v) != 0)
    {
        memo.ty = ty; memo.bpm = bpm; std::memcpy (memo.v, v, sizeof memo.v);
        memo.ok = make (memo.pic, *ty, v, bpm);
    }
    if (memo.ok) std::memcpy (static_cast<void*> (&out), &memo.pic, sizeof out);
    return memo.ok;
}
} // namespace pushfx
