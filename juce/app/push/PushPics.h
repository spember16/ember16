// [push2xy] The pictures of the XY / EUCLID / MOD display modes, drawn from View::pic (PushPicData.h) after the
// columns. Plain C++; included by PushView.h.
//   XY      columns 1-4: the field, the point (its halo = DEPTH), the trail, the target; X / Y / RELEASE / HOLD under it (encoders
//           1-4). Columns 5-8: GROUP, EDIT, DEPTH, TARGETS and what the pad moves on three tracks, live
//   EUCLID  one ring per column, turning under 12 o'clock as the track runs its loop: hits in the track colour, the one playing white
//   MOD     a row per column: from, to, how much, and what it does this moment
#pragma once
#include <cmath>
#include "PushView.h"

namespace push
{
namespace pics
{
constexpr int kFx = 14, kFy = 24, kFw = 452, kFh = 92;           // the XY field
inline float fieldX (int u) { return kFx + (u + 1000) * (kFw - 1) / 2000.0f; }
inline float fieldY (int u) { return kFy + (1000 - u) * (kFh - 1) / 2000.0f; }

inline void xy (Canvas& cv, const View& v)
{
    const auto& p = v.pic;
    const Theme& T = *cv.theme;
    const uint16_t ac = v.accent ? cv.ink (v.accent) : T.orange;
    cv.fill (kFx, kFy, kFw, kFh, look::well (cv));
    for (int i = 1; i < 8; ++i) { cv.fill (kFx + kFw * i / 8, kFy, 1, kFh, i == 4 ? look::gray (cv) : look::line (cv)); cv.fill (kFx, kFy + kFh * i / 8, kFw, 1, i == 4 ? look::gray (cv) : look::line (cv)); }
    cv.clip (kFx, kFy, kFw, kFh);
    for (int r = 0; r < 8; ++r)
        for (int c = 0; c < 8; ++c)
            if (p.held >> (r * 8 + c) & 1u)
            { const int x = kFx + c * kFw / 8, y = kFy + r * kFh / 8; cv.fill (x + 1, y + 1, kFx + (c + 1) * kFw / 8 - x - 1, kFy + (r + 1) * kFh / 8 - y - 1, blend565 (T.ground, ac, 12)); }
    const float px = fieldX (p.px), py = fieldY (p.py);
    cv.fill ((int) px, kFy, 1, kFh, blend565 (T.ground, ac, 22)); cv.fill (kFx, (int) py, kFw, 1, blend565 (T.ground, ac, 22));
    for (int i = p.ntrail - 1; i >= 0; --i)                      // older = smaller, fainter
        cv.disc (fieldX (p.trailX[i]), fieldY (p.trailY[i]), 4.0f - 0.3f * (float) i, blend565 (T.ground, ac, 26 - 2 * i));
    if (p.touch && (std::abs (p.tx - p.px) > 8 || std::abs (p.ty - p.py) > 8))
        cv.frame ((int) fieldX (p.tx) - 5, (int) fieldY (p.ty) - 5, 11, 11, T.max);   // where it is going
    cv.disc (px, py, 8.0f + 12.0f * (float) p.depth / 1000.0f, blend565 (T.ground, ac, p.touch || p.hold ? 14 : 8));    // DEPTH
    cv.disc (px, py, 6.0f, p.touch || p.hold ? T.max : ac);
    cv.noClip();
    static const char* const cn[4] = { "X", "Y", "RELEASE", "HOLD" };
    for (int i = 0; i < 4; ++i)
    {
        const int x = 120 * i + look::kInset, w = look::text (cv, cn[i], x, 133, 60, 0, look::S, look::gray (cv));
        look::text (cv, p.cap[i], x + w + 6, 133, look::kTextW - w - 6, 0, look::S, T.max);
    }
    for (int i = 0; i < p.nrow; ++i)
    {
        const auto& q = p.row[i];
        const int y = 78 + 24 * i; const uint16_t c = cv.ink (q.colour);
        cv.fill (494, y - 13, 3, 17, c);
        look::text (cv, q.track, 506, y, 118, 0, look::S, look::gray (cv));
        look::text (cv, q.dest, 632, y + 2, 140, 0, look::M, T.max);
        cv.fill (786, y - 7, 160, 6, look::line (cv)); cv.fill (786, y - 7, 160 * std::min (100, (int) q.level) / 100, 6, c);
    }
}

inline void ring (Canvas& cv, const PicData::Ring& g, float cx, float cy, float r, bool big)
{
    const Theme& T = *cv.theme;
    const uint16_t c = g.colour ? cv.ink (g.colour) : T.orange;
    const int n = g.n;
    if (n <= 0 || ! g.on)
    {   // not generated: a dim outline
        for (int k = 0; k < 32; ++k) { const float a = 6.2831853f * k / 32.0f; cv.disc (cx + r * std::cos (a), cy + r * std::sin (a), 1.0f, look::line (cv)); }
        return;
    }
    const float off = g.pos >= 0 ? (float) g.pos / 100.0f : 0.0f;    // the ring turns: the current step at the top
    const float small = n > 32 ? 0.7f : 1.0f, scale = big ? 1.3f : 1.0f;
    for (int j = 0; j < n; ++j)
    {
        const float a = 6.2831853f * ((float) j - off) / (float) n - 1.5707963f;
        const float x = cx + r * std::cos (a), y = cy + r * std::sin (a);
        const bool now = g.pos >= 0 && j == g.pos / 100 && g.cyc[j] != 0;
        if (now) { cv.disc (x, y, 6.0f * small * scale, T.max); continue; }
        switch (g.cyc[j])
        {
            case 1: cv.disc (x, y, 4.0f * small * scale, c); break;
            case 2: cv.disc (x, y, 5.0f * small * scale, blend565 (c, T.max, 12)); break;
            case 3: cv.disc (x, y, 3.0f * small * scale, blend565 (T.ground, c, 16)); break;
            default: cv.disc (x, y, 1.4f * small * scale, look::gray (cv)); break;
        }
    }
    if (g.live) cv.disc (cx, cy, 3.0f, T.green);                    // LIVE: plays without writing steps
}

inline void euclid (Canvas& cv, const View& v)
{
    const auto& p = v.pic;
    const Theme& T = *cv.theme;
    if (p.big >= 0 && p.big < 8)
    {   // a track held: its ring large over columns 7-8 (columns 1-6 = its settings)
        cv.clip (722, 24, 236, 113);
        ring (cv, p.ring[p.big], 840.0f, 80.0f, 44.0f, true);
        cv.noClip();
        return;
    }
    for (int i = 0; i < 8; ++i)
    {
        const auto& g = p.ring[i];
        cv.clip (120 * i, 24, 120, 113);
        ring (cv, g, 120.0f * i + 40.0f, 80.0f, 29.0f, false);
        cv.noClip();
        const int x = 120 * i + 76;
        if (! g.on) { look::text (cv, g.text, x, 84, 42, 0, look::S, look::faint (cv)); continue; }
        if (g.rhythm) { look::text (cv, g.text, 120 * i + 8, 131, 108, 1, look::S, g.sel ? T.max : look::gray (cv)); continue; }
        look::text (cv, g.text, x, 82, 43, 0, look::S, g.sel ? T.max : look::gray (cv));
        look::text (cv, g.sub, x, 99, 42, 0, look::S, look::gray (cv));
    }
}

inline void mod (Canvas& cv, const View& v)
{
    using namespace look;
    const auto& p = v.pic;
    const Theme& T = *cv.theme;
    const uint16_t ac = v.accent ? cv.ink (v.accent) : T.orange;
    for (int i = 0; i < 8; ++i)
    {
        const auto& c = v.col[i];
        const int x = 120 * i + kInset, m = x + kColW / 2;
        if (p.single && i != 2) { if (i < 5) { look::name (cv, c, 120 * i, 42); look::value (cv, c, 120 * i, 67, ac); if (i == 4) bar (cv, c, 120 * i, 86, 42, ac); } continue; }
        if (p.single) { look::name (cv, c, 120 * i, 42); look::value (cv, c, 120 * i, 67, ac); }
        else
        {
            if (! c.name[0]) continue;
            if (! p.nowOn[i]) { text (cv, "EMPTY", x, 60, kTextW, 0, S, faint (cv)); continue; }
            text (cv, c.name, x, 39, kTextW, 0, S, c.touched ? T.max : accentText (cv, ac));                 // "LFO ›", with a VIA "LFO · DIST ›"
            look::value (cv, c, 120 * i, 60, ac);
            text (cv, c.chip, x, 83, kTextW, 0, M, c.touched ? accentText (cv, ac) : T.max);               // how much
        }
        if (! p.nowOn[i]) continue;
        const int y = p.single ? 86 : 94, h = p.single ? 42 : 36, am = kColW / 2 * (c.pos - 500) / 500, n = std::max (-46, std::min (46, p.now[i] * 46 / 100));
        cv.fill (x, y, kColW, h, well (cv));
        cv.fill (am >= 0 ? m : m + am, y, std::max (1, std::abs (am)), h, tint (cv, T.max, 6));             // as far as it can go ..
        cv.fill (n >= 0 ? m : m + n, y + 5, std::max (1, std::abs (n)), h - 10, i == v.pic.sel || c.touched ? ac : tint (cv, ac, 22));   // .. and where it is now
        cv.fill (m, y, 1, h, gray (cv));
    }
}
} // namespace pics

inline void drawPic (Canvas& cv, const View& v)
{
    switch (v.pic.kind)
    {
        case PicData::Xy: pics::xy (cv, v); break;
        case PicData::Euclid: pics::euclid (cv, v); break;
        case PicData::Mod: pics::mod (cv, v); break;
        default: break;
    }
}
} // namespace push
