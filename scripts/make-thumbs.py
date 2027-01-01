#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Makes the theme previews of Settings → Appearance, src/icons/thumbs/*.png
# (needs Pillow):
#   python3 scripts/make-thumbs.py src/icons <orbit-indigo.png> <orbit-graphite.png> <ember.png> <bloom.png>
#
# Each is the theme's backdrop, cropped to the card's shape, at twice its
# size, with rounded corners in the alpha (the software renderer cannot clip
# to a round shape). Graphite, Glass and Light come from their backdrops in
# src/icons; the two Orbit ones from a still frame of the Orbit scene in each
# palette, which the app draws live and so has no picture of its own; Ember
# and Bloom from a still of their scene. A name after them makes only that one.
import sys
from PIL import Image, ImageDraw, ImageOps

icons, orbit_indigo, orbit_graphite, ember, bloom = sys.argv[1:6]
# 200 x 84 in the card, radiusRow (10) corners.
W, H, R = 400, 168, 20
SOURCES = {
    "dark": f"{icons}/graphite-still.jpg",
    "glass": f"{icons}/room-orbis.jpg",
    "light": f"{icons}/paper-light.jpg",
    "orbit-indigo": orbit_indigo,
    "orbit-graphite": orbit_graphite,
    "tactical": f"{icons}/hexfield.png",
    "ember": ember,
    "bloom": bloom,
}

for name, path in SOURCES.items():
    if sys.argv[6:] and name not in sys.argv[6:]:
        continue
    image = ImageOps.fit(Image.open(path).convert("RGB"), (W, H), Image.LANCZOS)
    if name == "orbit-graphite":
        # The still predates the cool graphite palette: its warm highlight
        # goes to the same cool grey as the rest of the scene.
        grey = ImageOps.grayscale(image)
        image = ImageOps.colorize(grey, (8, 9, 12), (236, 240, 248))
    mask = Image.new("L", (W, H), 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, W - 1, H - 1], R, fill=255)
    image = image.convert("RGBA")
    image.putalpha(mask)
    image.save(f"{icons}/thumbs/{name}.png", optimize=True)
