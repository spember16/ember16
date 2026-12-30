// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [sampleedit] the drawn parts of the sample tools (SampleEdit.h): the ZERO SNAP mark under the detail waveform (the
// free strip between the detail and the overview boxes, right-aligned; drawn only while ZERO SNAP is ON, so the stock
// look is unchanged when it is OFF) on SAMPLING/EDIT and the PLAYBACK full page.
#pragma once
extern "C" {
#include "../../../src/sp16.h"
}

namespace setools
{
inline void zeroSnapMark (emit_fn e, void* c, int rightX)
{
    draw_op_t o {};
    o.kind = OP_FILL; o.x = rightX - 7; o.y = 316; o.w = 6; o.h = 6; o.argb = 0xffe8a33cu;     // a lit dot (lamp colour)
    e (c, &o);
    o = {};
    o.kind = OP_TEXT; o.text = "ZERO SNAP"; o.x = rightX - 160; o.w = 150; o.y = 325; o.h = 16;
    o.size = 14; o.xscale = 90; o.argb = 0xffd0d0d0u; o.align = 2;
    e (c, &o);
}
}
