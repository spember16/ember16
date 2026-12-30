// [pushlook2] AFTERTOUCH SETTING on Push, drawn from View::at (PushPicData.h AtPic; PushAt.h fills it): WHAT = the 8 slots as columns, FEEL =
// the curve from finger to sound. Plain C++; included by PushView.h.
#pragma once
#include "PushView.h"

namespace push
{
inline void drawAt (Canvas& cv, const View& v, uint16_t ac)
{
    using namespace look;
    const auto& p = v.at; const Theme& T = *cv.theme;
    char t[24];
    if (! p.feel)
    {
        for (int i = 0; i < 8; ++i)
        {
            const auto& s = p.slot[i];
            const int x = 120 * i + kInset; const bool cur = i == p.cur;
            if (cur) cv.fill (120 * i + 6, 24, 3, 104, ac);
            if (! s.used)
            {
                std::snprintf (t, sizeof t, "SLOT %d", i + 1);
                text (cv, t, x, 38, kTextW, 0, S, cur ? gray (cv) : faint (cv)); text (cv, "EMPTY", x, 61, kTextW, 0, M, faint (cv));
                cv.fill (x, 94, kColW, 34, well (cv));
                continue;
            }
            text (cv, s.name, x, 38, kTextW, 0, S, cur ? T.max : gray (cv));
            text (cv, s.value, x, 61, kTextW, 0, M, accentText (cv, ac));
            if (p.releases) { const int w = text (cv, "RELEASE", x, 81, kTextW, 0, S, gray (cv)); text (cv, s.release, x + w + 5, 81, kTextW - w - 5, 0, S, T.max); }
            else text (cv, s.range, x, 81, kTextW, 0, S, T.max);
            const int a = kColW * s.lo / 1000, b = kColW * s.hi / 1000, n = kColW * s.now / 1000;
            cv.fill (x, 94, kColW, 34, well (cv));
            cv.fill (x + std::min (a, b), 94, std::max (2, std::abs (b - a)), 34, tint (cv, ac, 9));
            cv.fill (x + std::min (a, n), 94, std::abs (n - a), 34, ac);
            cv.fill (x + std::max (0, std::min (kColW - 3, n - 1)), 94, 3, 34, T.max);
        }
        for (int i = 0; i < 8; ++i) if (p.dest >> (p.base + i) & 1u) text (cv, "AT ON", 120 * i + kInset, 139, kColW, 2, S, T.max);
        return;
    }
    for (int i = 0; i < 5; ++i) knobSmall (cv, v.col[i], 120 * i, ac);
    text (cv, "SENSITIVITY TO ATTACK: THIS SP-16, EVERY PROJECT", 614, 33, 332, 0, S, gray (cv));
    text (cv, "RELEASE: THIS PROJECT", 614, 50, 332, 0, S, gray (cv));
    constexpr int x0 = 14, w = 572, y0 = 134, h = 60;
    cv.fill (x0, y0 - h - 3, w, h + 5, well (cv));
    const int dead = w * p.dead / 1000;
    if (dead > 0) { cv.fill (x0, y0 - h - 3, dead, h + 5, line (cv)); if (dead > 58) text (cv, "IGNORED", x0, y0 - 6, dead, 1, S, gray (cv)); }
    const auto yOf = [&] (int o) { return y0 - (float) h * o / 1000.0f; };
    for (int i = 1; i <= 64; ++i) cv.line2 (x0 + w * (i - 1) / 64.0f, yOf (p.curve[i - 1]), x0 + w * i / 64.0f, yOf (p.curve[i]), ac);
    const int fx = x0 + w * p.raw / 1000;
    cv.fill (fx, y0 - h - 3, 1, h + 5, gray (cv));
    cv.disc ((float) std::max (x0 + 6, std::min (x0 + w - 6, fx)), std::min (y0 - 4.0f, std::max (y0 - h + 4.0f, yOf (p.out))), 6.0f, T.max);
    std::snprintf (t, sizeof t, "%d %%", (p.raw + 5) / 10);
    text (cv, "YOUR FINGER", 614, 76, 110, 0, S, gray (cv)); text (cv, t, 614, 104, 110, 0, L, T.max);
    std::snprintf (t, sizeof t, "%d %%", (p.out + 5) / 10);
    text (cv, "WHAT THE SOUND GETS", 734, 76, 212, 0, S, gray (cv)); text (cv, t, 734, 104, 140, 0, L, accentText (cv, ac));
    cv.fill (614, 114, 332, 14, line (cv)); cv.fill (614, 114, 332 * std::min (1000, (int) p.out) / 1000, 14, ac);
}
} // namespace push
