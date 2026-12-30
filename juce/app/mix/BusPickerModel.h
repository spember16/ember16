// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [busfx] the MASTER/SEND FX picker model (mix/BusPick.h choices -> src/fxpage.h fxpicker_model_t): page 1 = stock's
// 11 bus tiles, page 2+ = the insert effects (marked as ours, like the track picker). JUCE-free: the app's
// MixFxPage and tools/render_fxpicker.cpp fill it the same way.
#pragma once
#include "BusPick.h"
#include "../fx/FxPageModel.h"

namespace mix
{
// [package] extraFx = false: stop at the first of our effects (they are a suffix after stock's bank and its insert
// twins, so tile i stays choice i for MixFxPage / mixtree::setType)
inline void fillBusPicker (fxpicker_model_t& pm, int current, bool extraFx = true)
{
    pm = {};
    const auto& ch = busChoices();
    for (size_t i = 0; i < ch.size() && (int) i < FXPICK_MAX; ++i)
    {
        const auto& c = ch[i];
        if (! extraFx && (int) i >= kBusPage1 && ! fxvis::stockTile (c.tree)) break;   // [package]
        const int k = pm.n++;
        pm.caption[k] = c.caption;
        if (i == 0) pm.code[k] = 0;
        else if (c.bank >= 0) pm.code[k] = bankCode (c.bank);
        else
        {
            const auto* ex = fx::extra (c.tree);
            pm.code[k] = ex != nullptr && ex->icon == nullptr ? ex->pickerCode : -1;   // [uipolish] our own icon wins over spare stock art (AUTO WAH, TREMOLO)
            pm.own_icon[k] = pm.code[k] < 0 ? fx::iconImage (ex, k == current) : nullptr;
            pm.ours[k] = 1;
            fxvis::pickerNote (pm, k, ex);                                             // [airwindows]
        }
    }
    pm.page1 = kBusPage1;
    pm.current = current >= 0 && current < pm.n ? current : 0;
    pm.page = fxpicker_page_of (&pm, pm.current);
}
}
