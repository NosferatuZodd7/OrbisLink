#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# The pictures of the card about OrbisLink TV (qml/orbislink/SiblingTipCard.qml),
# written to src/icons/sibling/ and committed; nothing here runs at build or
# run time.
#
# * tv-logo.png, tv-logo@2x.png: OrbisLink TV's launcher logo (the same
#   author's artwork), only scaled down to 48 and 96 px.
# * tv-consoles.png: one of OrbisLink TV's own screenshots (fake data), scaled
#   down to 960x540.
# * releases-qr.png: the releases page's URL as a QR code, 1 px per module
#   with a 4-module quiet zone, drawn scaled up without smoothing.
#
# Dev-time tools only, not app dependencies: Pillow and segno
# (pip install --user segno).
#
#   python3 scripts/make-sibling-tip-assets.py <OrbisLinkTV checkout>
import os
import sys

import segno
from PIL import Image

URL = "https://github.com/NosferatuZodd7/OrbisLinkTV/releases"


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: make-sibling-tip-assets.py <OrbisLinkTV checkout>")
    tv = sys.argv[1]
    out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "icons", "sibling")
    os.makedirs(out, exist_ok=True)

    logo = Image.open(os.path.join(tv, "app/src/main/res/drawable-nodpi/orbislinktv_logo.png")).convert("RGBA")
    for size, name in ((48, "tv-logo.png"), (96, "tv-logo@2x.png")):
        logo.resize((size, size), Image.LANCZOS).save(os.path.join(out, name), optimize=True)

    shot = Image.open(os.path.join(tv, "docs/screenshots/consoles-medium-1080p.png")).convert("RGB")
    shot.resize((960, 540), Image.LANCZOS).save(os.path.join(out, "tv-consoles.png"), optimize=True)

    qr = segno.make(URL, error="m", boost_error=False, micro=False)
    qr.save(os.path.join(out, "releases-qr.png"), scale=1, border=4)


if __name__ == "__main__":
    main()
