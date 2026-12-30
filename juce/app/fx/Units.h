// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [uipolish] Value text house style (docs/UI_STYLE.md section 3, UI sweep C2) for the texts our code formats (our
// effects' Def::format, the MIDI FX's Def::format / value lists): a space between a number and its unit ("250 ms",
// "1.0 kHz", "-6.0 dB", "3.5 oct"; "%" stays attached: "100%"), and a sign only on a non-zero value ("0", "0.0 dB",
// "+3", "-3"; never "+0"). Stock types keep stock's bare numbers (fx/FxPageModel.h stripUnit). JUCE-free.
#pragma once
#include <cstring>

namespace fxunits
{
inline bool digit (char c) { return c >= '0' && c <= '9'; }
inline void tidy (char* s, size_t cap)
{
    if (s == nullptr || cap == 0 || s[0] == 0) return;
    if ((s[0] == '+' || s[0] == '-') && digit (s[1]))                 // "+0", "+0.0 dB", "-0.0": no sign on zero
    {
        const char* p = s + 1;
        while (*p == '0' || *p == '.') ++p;
        if (! digit (*p)) std::memmove (s, s + 1, std::strlen (s));
    }
    static const char* const units[] = { "kHz", "Hz", "ms", "dB", "oct" };
    const size_t n = std::strlen (s);
    for (const char* u : units)
    {
        const size_t m = std::strlen (u);
        if (n > m && ! std::strcmp (s + n - m, u) && digit (s[n - m - 1]))
        {
            if (n + 2 > cap) return;
            std::memmove (s + n - m + 1, s + n - m, m + 1);
            s[n - m] = ' ';
            return;
        }
    }
}
}
