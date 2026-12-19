#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Makes the backdrops in src/icons (needs Pillow and numpy):
#   python3 scripts/make-room.py src/icons [name ...]
#
# room-dark.jpg, room-light.jpg: a soft, out-of-focus room for the glass to
# float in, drawn from simple shapes, then blurred heavily; a warm evening
# (dark) and a bright daytime interior (light).
# room-orbis.jpg (Glass): the dark room with no new detail, gradient-mapped
# by its brightness onto the logo's colours, from near-black indigo to azure.
# graphite-still.jpg (Graphite): a still graphite gradient with one faint
# azure glow at the top left.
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

MAKERS = {
    "room-dark": lambda: room("dark"),
    "room-light": lambda: room("light"),
    "room-orbis": orbis_room,
    "graphite-still": lambda: still((26, 29, 35), (10, 11, 14), [(0.0, 0.0, 0.75, 0.9, (79, 195, 255), 0.075)]),
    "paper-light": lambda: still((238, 234, 251), (230, 226, 247),
                                 [(0.852, 0.113, 0.352, 0.438, (156, 134, 255), 0.30),
                                  (0.156, 0.925, 0.312, 0.400, (79, 195, 255), 0.22)]),
}
for name in sys.argv[2:] or MAKERS:
    MAKERS[name]().save(f"{out}/{name}.jpg", quality=90 if name != "room-dark" and name != "room-light" else 86,
                        optimize=True)
