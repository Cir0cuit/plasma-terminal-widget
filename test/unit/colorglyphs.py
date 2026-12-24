#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Makes colorglyphs.ttf, the font tst_display.cpp uses for symbols: it has a
# table of colors, as fonts with emoji have, but only some glyphs use it. Only
# needed to change that file; needs fontTools.
#
#   test/unit/colorglyphs.py test/unit/colorglyphs.ttf

import sys

from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen


def box(left, bottom, right, top):
    pen = TTGlyphPen(None)
    pen.moveTo((left, bottom))
    pen.lineTo((left, top))
    pen.lineTo((right, top))
    pen.lineTo((right, bottom))
    pen.closePath()
    return pen.glyph()


glyphs = {
    ".notdef": (600, box(50, 0, 550, 700)),
    "space": (600, TTGlyphPen(None).glyph()),
    "letter": (600, box(100, 0, 500, 500)),
    "accent": (0, box(-400, 600, -200, 700)),
    "symbol": (600, box(100, 100, 500, 500)),
    # two glyphs in color, for one cell and for two; their own outlines are
    # what a program without color support shows
    "star": (600, box(100, 100, 500, 500)),
    "face": (1200, box(100, 0, 1100, 700)),
    "star.left": (600, box(100, 100, 300, 500)),
    "star.right": (600, box(300, 100, 500, 500)),
    "face.left": (1200, box(100, 0, 600, 700)),
    "face.right": (1200, box(600, 0, 1100, 700)),
}
characters = {code: "letter" for code in range(0x21, 0x7F)}
characters.update({0x20: "space", 0xFE0E: "space", 0x301: "accent"})
# check mark, cross, arrow, triangle
characters.update({code: "symbol" for code in (0x2713, 0x2717, 0x2794, 0x25B6)})
characters.update({0x2B50: "star", 0x1F600: "face"})

font = FontBuilder(1000, isTTF=True)
font.setupGlyphOrder(list(glyphs))
font.setupCharacterMap(characters)
font.setupGlyf({name: glyph for name, (_, glyph) in glyphs.items()})
font.setupHorizontalMetrics({name: (advance, font.font["glyf"][name].xMin if glyph.numberOfContours else 0)
                             for name, (advance, glyph) in glyphs.items()})
font.setupHorizontalHeader(ascent=800, descent=-200)
font.setupNameTable({"familyName": "Plasma Terminal Color Glyphs", "styleName": "Regular"})
font.setupOS2(sTypoAscender=800, sTypoDescender=-200, usWinAscent=800, usWinDescent=200, xAvgCharWidth=600)
font.setupPost(isFixedPitch=1)
font.setupCOLR({"star": [("star.left", 0), ("star.right", 1)], "face": [("face.left", 0), ("face.right", 1)]}, version=0)
font.setupCPAL([[(0, 0, 1, 1), (1, 1, 0, 1)]])
font.font["head"].created = font.font["head"].modified = 0
font.font.recalcTimestamp = False
font.save(sys.argv[1])
