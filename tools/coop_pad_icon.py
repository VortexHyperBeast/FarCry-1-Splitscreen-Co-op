#!/usr/bin/env python3
"""Draws the small controller icon of the co-op players page (PAD 1-4, dragged onto a view).

Writes docs/coop/data/Textures/Coop/pad_icon.dds (DXT5, 256x128, white body with
dark details on transparent: the game tints it with the player's colour).
Run from the repo root:  python3 tools/coop_pad_icon.py [preview.png]
"""
import sys
from PIL import Image, ImageDraw

SS = 4
W, H = 256 * SS, 128 * SS
OUT = "docs/coop/data/Textures/Coop/pad_icon.dds"


def bezier(p0, p1, p2, p3, n=24):
    for i in range(n):
        t = i / n
        u = 1 - t
        yield tuple(u ** 3 * a + 3 * u * u * t * b + 3 * u * t * t * c + t ** 3 * d for a, b, c, d in zip(p0, p1, p2, p3))


def body():
    """The outline, right half from the top middle round to the bottom middle, then mirrored."""
    segs = [
        ((128, 24), (150, 24), (156, 24), (166, 18)),
        ((166, 18), (180, 10), (200, 12), (208, 24)),
        ((208, 24), (222, 44), (234, 76), (234, 98)),
        ((234, 98), (234, 118), (216, 124), (202, 110)),
        ((202, 110), (190, 98), (182, 88), (168, 88)),
        ((168, 88), (150, 88), (140, 88), (128, 88)),
    ]
    right = [p for s in segs for p in bezier(*s)]
    return right + [(256 - x, y) for x, y in reversed(right)]


def main():
    img = Image.new("RGBA", (W, H), (255, 255, 255, 0))
    d = ImageDraw.Draw(img)
    dark = (30, 34, 34, 255)

    def circle(x, y, r, c):
        d.ellipse([(x - r) * SS, (y - r) * SS, (x + r) * SS, (y + r) * SS], fill=c)

    def rect(x, y, w, h, c, r=2):
        d.rounded_rectangle([x * SS, y * SS, (x + w) * SS, (y + h) * SS], r * SS, fill=c)

    white = (255, 255, 255, 255)
    rect(56, 6, 34, 16, (200, 200, 200, 255), 6)      # shoulder buttons
    rect(166, 6, 34, 16, (200, 200, 200, 255), 6)
    d.polygon([(x * SS, y * SS) for x, y in body()], fill=white)
    rect(56, 40, 28, 9, dark)                         # D-pad
    rect(65.5, 30.5, 9, 28, dark)
    for x, y in ((186, 30), (186, 58), (172, 44), (200, 44)):
        circle(x, y, 6, dark)
    for x in (98, 158):                               # sticks
        circle(x, 68, 13, dark)
        circle(x, 68, 8, (150, 150, 150, 255))
    rect(108, 38, 12, 6, dark, 3)                     # BACK, START
    rect(136, 38, 12, 6, dark, 3)
    img = img.resize((256, 128), Image.LANCZOS)
    img.save(OUT, pixel_format="DXT5")
    if len(sys.argv) > 1:
        bg = Image.new("RGBA", (256, 128), (20, 30, 40, 255))
        bg.alpha_composite(img)
        bg.save(sys.argv[1])


main()
