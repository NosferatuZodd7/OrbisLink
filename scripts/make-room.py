#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Makes the backdrops in src/icons (needs Pillow and numpy):
#   python3 scripts/make-room.py src/icons [name ...]
#
# room-orbis.jpg (Glass): a soft, out-of-focus room drawn from simple shapes
# and blurred heavily (the warm evening room the app had before, made here
# and not kept), gradient-mapped by its brightness onto the logo's colours,
# from near-black indigo to azure.
# graphite-still.jpg (Graphite): a still graphite gradient with one faint
# azure glow at the top left.
# ember-still.jpg, bloom-still.jpg (Ember, Bloom): near-black charcoal, the
# light of the fire or of the rose from the bottom right.
# hexfield.png (Tactical): a field of hexagons on black, amber towards one
# corner. hexlines.png: its lines alone, for the light that follows a game's
# sound. caution.png: one tile of Tactical's caution band.
# paper-light.jpg (Light): lavender paper, a violet glow top right and an
# azure one bottom left.
import sys, random
import numpy as np
from PIL import Image, ImageDraw, ImageFilter
out = sys.argv[1]
W, H = 1920, 1200

def room(mood):
    random.seed(7)
    dark = mood == "dark"
    img = Image.new("RGB", (W, H))
    d = ImageDraw.Draw(img)
    top, bottom = ((44, 34, 28), (18, 14, 12)) if dark else ((222, 218, 212), (186, 180, 172))
    for y in range(H):
        t = y / H
        d.line([(0, y), (W, y)], fill=tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3)))
    # Back wall, a lighter block in the middle distance.
    d.rectangle([W * 0.18, H * 0.10, W * 0.78, H * 0.70], fill=(70, 54, 44) if dark else (236, 233, 228))
    # Wooden slats on the right.
    for i in range(16):
        x = W * 0.80 + i * 26
        d.rectangle([x, H * 0.12, x + 13, H * 0.72], fill=(96, 62, 38) if dark else (196, 182, 166))
    # A tall window of daylight on the left.
    d.rectangle([W * 0.02, H * 0.05, W * 0.16, H * 0.62], fill=(232, 205, 160) if dark else (250, 250, 248))
    # Ceiling light strips.
    for x in (0.25, 0.48, 0.70):
        d.rectangle([W * x, H * 0.03, W * (x + 0.14), H * 0.045], fill=(255, 236, 200) if dark else (255, 255, 255))
    # Floor.
    d.rectangle([0, H * 0.72, W, H], fill=(58, 44, 36) if dark else (204, 200, 194))
    # A plant (dark mass) at the left, a sofa (pale) at the right, a lamp.
    d.ellipse([W * -0.04, H * 0.30, W * 0.12, H * 0.90], fill=(24, 30, 20) if dark else (92, 104, 84))
    d.rounded_rectangle([W * 0.70, H * 0.62, W * 1.02, H * 0.92], 60, fill=(196, 176, 150) if dark else (244, 242, 238))
    d.ellipse([W * 0.86, H * 0.40, W * 0.94, H * 0.52], fill=(255, 190, 110) if dark else (250, 230, 200))
    # A low table with warm reflections.
    d.ellipse([W * 0.38, H * 0.78, W * 0.60, H * 0.88], fill=(120, 86, 56) if dark else (172, 160, 146))
    img = img.filter(ImageFilter.GaussianBlur(46)).filter(ImageFilter.GaussianBlur(28))
    # A little grain, so the gradients do not band.
    a = np.asarray(img).astype(np.float32)
    a += np.random.default_rng(3).normal(0, 1.6, a.shape)
    return Image.fromarray(np.clip(a, 0, 255).astype(np.uint8))

def grain(a, amount=1.6):
    a = a + np.random.default_rng(3).normal(0, amount, a.shape)
    return Image.fromarray(np.clip(a, 0, 255).astype(np.uint8))

def orbis_room():
    # Brightness of the dark room -> colour: (level, r, g, b), measured on
    # the Orbis proposal and extended to azure at the top.
    stops = [(0, 6, 5, 13), (24, 13, 10, 29), (56, 21, 16, 48), (96, 39, 29, 90), (128, 56, 41, 127),
             (176, 98, 79, 199), (188, 107, 95, 220), (208, 98, 140, 236), (255, 90, 215, 255)]
    a = np.asarray(room("dark")).astype(np.float32)
    level = 0.299 * a[..., 0] + 0.587 * a[..., 1] + 0.114 * a[..., 2]
    xs = [s[0] for s in stops]
    mapped = np.stack([np.interp(level, xs, [s[i] for s in stops]) for i in (1, 2, 3)], axis=-1)
    return grain(mapped, 1.2)

def still(top, bottom, glows):
    """A vertical gradient with elliptical glows laid over it.

    Each glow is (centre x, centre y, radius x, radius y, (r, g, b), alpha),
    in fractions of the picture; it fades linearly to nothing at its edge.
    """
    t = np.linspace(0, 1, H)[:, None, None]
    a = np.array(top, np.float32) + (np.array(bottom, np.float32) - np.array(top, np.float32)) * t
    a = np.repeat(a, W, axis=1)
    y, x = np.mgrid[0:H, 0:W].astype(np.float32)
    for cx, cy, rx, ry, colour, alpha in glows:
        d = np.sqrt(((x - cx * W) / (rx * W)) ** 2 + ((y - cy * H) / (ry * H)) ** 2)
        k = (np.clip(1 - d, 0, 1) * alpha)[..., None]
        a = a + (np.array(colour, np.float32) - a) * k
    return grain(a, 1.0)

def hexfield(lit=False):
    """Pointy hexagons of a 44 px side: thin amber lines, a few of them lit. `lit`: the lines alone, at full strength."""
    side, scale = 44, 2
    w, h = W * scale, H * scale
    lines = Image.new("L", (w, h), 0)
    d = ImageDraw.Draw(lines)
    random.seed(11)
    step_x, step_y, r = side * 3 ** 0.5 * scale, side * 1.5 * scale, side * scale
    corners = [(np.sin(np.pi / 3 * i), -np.cos(np.pi / 3 * i)) for i in range(7)]
    for row in range(-1, int(h / step_y) + 2):
        for column in range(-1, int(w / step_x) + 2):
            cx, cy = (column + (row % 2) / 2) * step_x, row * step_y
            if random.random() < 0.05 and not lit:
                d.polygon([(cx + x * r * 0.9, cy + y * r * 0.9) for x, y in corners], fill=36)
            d.line([(cx + x * r, cy + y * r) for x, y in corners], fill=255 if lit else 150, width=4 if lit else 3)
    lines = lines.resize((W, H), Image.LANCZOS)
    if lit:
        field = Image.new("RGBA", (W, H), (240, 135, 36, 0))
        field.putalpha(lines)
        return field
    lines = np.asarray(lines).astype(np.float32) / 255
    y, x = np.mgrid[0:H, 0:W].astype(np.float32)
    # Strong at the top right, gone towards the bottom left.
    reach = np.clip(1.15 - np.hypot((x - W) / W, y / H), 0.10, 1)
    light = (lines * reach * 0.38)[..., None]
    a = np.array((6, 4, 5), np.float32) + (np.array((240, 135, 36), np.float32) - np.array((6, 4, 5), np.float32)) * light
    return Image.fromarray(np.clip(a, 0, 255).astype(np.uint8)).quantize(64)

def caution():
    """Stripes at 45 degrees: 32 x 16 px, twice the 16 x 8 it is shown at."""
    w, h, scale = 32, 16, 8
    y, x = np.mgrid[0:h * scale, 0:w * scale] / scale
    amber = ((x + y) % 16 < 8)[..., None]
    a = np.where(amber, np.array((234, 166, 38)), np.array((20, 10, 5))).astype(np.uint8)
    return Image.fromarray(a).resize((w, h), Image.BOX)

MAKERS = {
    "ember-still": lambda: still((16, 14, 12), (11, 10, 9), [(1.0, 1.05, 0.85, 0.95, (150, 82, 28), 0.22)]),
    "bloom-still": lambda: still((16, 13, 16), (11, 9, 11), [(1.0, 1.05, 0.85, 0.95, (150, 44, 84), 0.20)]),
    "hexfield": hexfield,
    "hexlines": lambda: hexfield(lit=True),
    "caution": caution,
    "room-orbis": orbis_room,
    "graphite-still": lambda: still((26, 29, 35), (10, 11, 14), [(0.0, 0.0, 0.75, 0.9, (79, 195, 255), 0.075)]),
    "paper-light": lambda: still((238, 234, 251), (230, 226, 247),
                                 [(0.852, 0.113, 0.352, 0.438, (156, 134, 255), 0.30),
                                  (0.156, 0.925, 0.312, 0.400, (79, 195, 255), 0.22)]),
}
for name in sys.argv[2:] or MAKERS:
    if name in ("hexfield", "hexlines", "caution"):
        MAKERS[name]().save(f"{out}/{name}.png", optimize=True)
    else:
        MAKERS[name]().save(f"{out}/{name}.jpg", quality=90, optimize=True)
