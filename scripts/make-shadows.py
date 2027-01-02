#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Makes the shadows under floating surfaces, src/icons/shadow/*.png (needs
# Pillow): python3 scripts/make-shadows.py src/icons/shadow
#
# One 9-slice picture per elevation and per light: a rounded rectangle of the
# level's radius, blurred as the token's blur, in the shadow's colour at full
# strength. Plate draws it with a BorderImage at the token's opacity
# (Theme.shadowFor), so it costs a picture and works the same under the
# software renderer. The numbers follow Tokens.mjs (elevation1-3, glowInUse).
import sys
from PIL import Image, ImageDraw, ImageFilter

out = sys.argv[1]
# name: (blur, corner radius); the y offset is applied by Plate.
LEVELS = {"e1": (28, 30), "e2": (24, 18), "e3": (48, 24), "glow": (28, 18)}
COLOURS = {
    "dark": {"e1": (0, 0, 0), "e2": (0, 0, 0), "e3": (0, 0, 0), "glow": (156, 134, 255)},
    "light": {"e1": (18, 14, 51), "e2": (18, 14, 51), "e3": (18, 14, 51), "glow": (85, 50, 214)},
}

for name, (blur, radius) in LEVELS.items():
    size = 2 * (blur + radius) + 2
    mask = Image.new("L", (size, size), 0)
    ImageDraw.Draw(mask).rounded_rectangle([blur, blur, size - blur - 1, size - blur - 1], radius, fill=255)
    # A CSS blur of B is a Gaussian of sigma B / 2.
    mask = mask.filter(ImageFilter.GaussianBlur(blur / 2))
    for light, colours in COLOURS.items():
        image = Image.new("RGBA", (size, size), colours[name] + (0,))
        image.putalpha(mask)
        image.save(f"{out}/{name}-{light}.png", optimize=True)

# The glows of the themes lit in another colour (glowPicture in Tokens.mjs).
glow = Image.open(f"{out}/glow-dark.png")
for name, colour in {"amber": (240, 140, 44), "rose": (240, 110, 154)}.items():
    lit = Image.new("RGBA", glow.size, colour + (0,))
    lit.putalpha(glow.getchannel("A"))
    lit.save(f"{out}/glow-{name}.png", optimize=True)
