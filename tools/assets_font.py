#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 the EMBER16 authors
"""[ownassets] Our UI font from Jost (SIL OFL 1.1): the weight-500 instance of the variable font, narrowed to a width
factor and given compact vertical metrics so the text fits the stock layout's boxes (docs/ASSETS_PLAN.md section 3). Needs fontTools.

usage: tools/assets_font.py <Jost[wght].ttf> <weight> <width %> <out.ttf>
The family is renamed "Ember16 Sans" (a Modified Version under the OFL; Jost has no Reserved Font Name), the OFL
notice is kept.
"""
import sys
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer


def main():
    src, wght, width, out = sys.argv[1], float(sys.argv[2]), float(sys.argv[3]) / 100.0, sys.argv[4]
    f = instancer.instantiateVariableFont(TTFont(src), {"wght": wght})
    glyf, hmtx = f["glyf"], f["hmtx"]
    for name in f.getGlyphOrder():
        g = glyf[name]
        if g.isComposite():
            for c in g.components: c.x = round(c.x * width)
        elif g.numberOfContours > 0:
            g.coordinates.scale((width, 1.0)); g.coordinates.toInt()
        adv, lsb = hmtx[name]
        hmtx[name] = (round(adv * width), round(lsb * width))
    for name in f.getGlyphOrder(): glyf[name].recalcBounds(glyf)
    if "GPOS" in f: del f["GPOS"]        # kerning / marks: the app draws without kerning (JuceRenderer, text.c)
    f["head"].xMin = round(f["head"].xMin * width); f["head"].xMax = round(f["head"].xMax * width)
    f["OS/2"].xAvgCharWidth = round(f["OS/2"].xAvgCharWidth * width)
    # vertical metrics: ascent 0.96 em, descent 0.24 em, the proportions the layout's text boxes were made for (Jost's
    # own 1.07 / 0.375 made every line box taller: lines overlapped their neighbours' boxes)
    upm = f["head"].unitsPerEm
    asc, desc = round(0.963 * upm), round(0.236 * upm)
    f["hhea"].ascent, f["hhea"].descent, f["hhea"].lineGap = asc, -desc, 0
    o = f["OS/2"]
    o.sTypoAscender, o.sTypoDescender, o.sTypoLineGap, o.usWinAscent, o.usWinDescent = asc, -desc, 0, asc, desc
    fam = "Ember16 Sans"
    for rec in f["name"].names:
        if rec.nameID in (1, 16): rec.string = fam
        elif rec.nameID == 4: rec.string = fam + " Medium"
        elif rec.nameID == 6: rec.string = "Ember16Sans-Medium"
        elif rec.nameID == 3: rec.string = "Ember16Sans-Medium; from Jost (OFL), weight %d, width %d %%" % (wght, width * 100)
    f.save(out)


if __name__ == "__main__":
    main()
