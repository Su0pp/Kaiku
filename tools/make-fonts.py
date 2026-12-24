#!/usr/bin/env python3
"""Makes the fonts Kaiku brings along (data/fonts/GoogleSans-*.ttf) from the variable Google Sans.

  pip install fonttools
  # GoogleSans[GRAD,opsz,wght].ttf from https://github.com/google/fonts/tree/main/ofl/googlesans
  tools/make-fonts.py 'GoogleSans[GRAD,opsz,wght].ttf'

One plain file per weight the interface uses, with Latin, Greek and Cyrillic; the system's fonts do the rest. The files
are committed, so building Kaiku does not need this.
"""
import os
import sys

from fontTools import subset
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer

if len(sys.argv) != 2:
    sys.exit(__doc__)
out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "data", "fonts")
os.makedirs(out, exist_ok=True)

RANGES = [(0x20, 0x24F), (0x250, 0x36F), (0x370, 0x3FF), (0x400, 0x52F), (0x1E00, 0x1EFF), (0x1F00, 0x1FFF),
          (0x2000, 0x206F), (0x2070, 0x209F), (0x20A0, 0x20CF), (0x2100, 0x214F), (0x2150, 0x218F), (0x2190, 0x21FF),
          (0x2200, 0x22FF), (0x25A0, 0x25FF), (0x2C60, 0x2C7F), (0xA720, 0xA7FF), (0xFB00, 0xFB06)]

for style, weight in (("Regular", 400), ("Medium", 500), ("Bold", 700)):
    font = instancer.instantiateVariableFont(TTFont(sys.argv[1]), {"GRAD": 0, "opsz": 18, "wght": weight})
    options = subset.Options()
    options.layout_features = ["*"]
    options.name_IDs = ["*"]
    options.notdef_outline = True
    s = subset.Subsetter(options)
    s.populate(unicodes=[u for a, b in RANGES for u in range(a, b + 1)])
    s.subset(font)
    # one family with three weights, whatever name an operating system looks at
    name = font["name"]
    for i in (16, 17, 21, 22, 25):
        name.removeNames(nameID=i)
    for i, text in ((1, "Google Sans"), (2, style), (4, f"Google Sans {style}"), (6, f"GoogleSans-{style}")):
        name.removeNames(nameID=i)
        name.setName(text, i, 3, 1, 0x409)
    font["OS/2"].usWeightClass = weight
    bold = weight == 700
    font["OS/2"].fsSelection = (font["OS/2"].fsSelection & ~0x61) | (0x20 if bold else 0x40)
    font["head"].macStyle = 1 if bold else 0
    path = os.path.join(out, f"GoogleSans-{style}.ttf")
    font.save(path)
    print(os.path.basename(path), len(font.getBestCmap()), "characters,", os.path.getsize(path), "bytes")
