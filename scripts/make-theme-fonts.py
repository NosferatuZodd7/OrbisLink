#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Makes the changed typefaces of third-party/theme-fonts from the originals
# (Google Fonts, static TrueType files). Needs fonttools.
#
#   python3 scripts/make-theme-fonts.py <folder>
#
# The folder holds BarlowCondensed-{Medium,SemiBold,Bold}.ttf,
# EBGaramond-SemiBold.ttf and ShipporiMinchoB1-ExtraBold.ttf.
import json
import re
import sys
from pathlib import Path

from fontTools import subset
from fontTools.ttLib import TTFont

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "third-party/theme-fonts"


def cut(source, target, characters):
    options = subset.Options()
    options.layout_features = ["kern", "liga", "mark", "mkmk", "ccmp", "locl"]
    options.name_IDs = ["*"]
    options.notdef_outline = True
    font = subset.load_font(str(source), options)
    cutter = subset.Subsetter(options)
    cutter.populate(unicodes=characters)
    cutter.subset(font)
    subset.save_font(font, str(target), options)


def main():
    folder = Path(sys.argv[1])
    for weight in ("Medium", "SemiBold", "Bold"):
        font = TTFont(folder / f"BarlowCondensed-{weight}.ttf")
        for number, name in ((16, "Barlow Condensed"), (17, weight)):
            font["name"].setName(name, number, 3, 1, 0x409)
        font.save(OUT / f"BarlowCondensed-{weight}.ttf")
    latin = list(range(0x20, 0x250)) + list(range(0x2010, 0x2040)) + [0x20AC, 0x2122, 0x2192, 0x2212]
    cut(folder / "EBGaramond-SemiBold.ttf", OUT / "EBGaramond-SemiBold.ttf", latin)
    text = (ROOT / "qml/orbislink/Tokens.mjs").read_text(encoding="utf-8")
    marks = json.loads(re.search(r"export const MARKS = (\{.*?\n\});", text, re.S).group(1))
    characters = sorted({ord(c) for mark in marks.values() for c in mark} | {0x20})
    cut(folder / "ShipporiMinchoB1-ExtraBold.ttf", OUT / "ShipporiMinchoB1-Marks.ttf", characters)


if __name__ == "__main__":
    main()
