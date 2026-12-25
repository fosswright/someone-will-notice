#!/usr/bin/env python3
"""The desktop icon: the campfire sprite on the night's ground, out of the atlas.

usage: tools/icon.py            writes dist/pc/icon.ico and dist/pc/icon.png
"""
import os
import re
import struct

from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CELL = 16
CLEAR = 31   # the atlas's empty index (SPR_TRANSPARENT)
SIZES = (16, 32, 48, 64, 128, 256)
NIGHT = (0x1E, 0x1B, 0x22, 255)
GLOW = ((9, (0x2B, 0x19, 0x17, 255)), (7, (0x42, 0x26, 0x22, 255)))


def sprite(name):
    ids = open(os.path.join(ROOT, "src/render/sprite_ids.h")).read()
    n = int(re.search(r"#define SPR_%s\s+(\d+)" % name, ids).group(1))
    raw = open(os.path.join(ROOT, "assets/sprites16.bin"), "rb").read()
    count, pal_n = struct.unpack("<HH", raw[4:8])
    pal = struct.unpack("<%dI" % pal_n, raw[8:8 + pal_n * 4])
    at = 8 + pal_n * 4 + n * CELL * CELL
    assert raw[:4] == b"TW16" and n < count
    px = raw[at:at + CELL * CELL]
    out = Image.new("RGBA", (CELL, CELL))
    for i, p in enumerate(px):
        if p != CLEAR:
            c = pal[p]
            out.putpixel((i % CELL, i // CELL),
                         ((c >> 16) & 255, (c >> 8) & 255, c & 255, 255))
    return out


def icon():
    img = Image.new("RGBA", (CELL, CELL), NIGHT)
    for r, colour in GLOW:
        for y in range(CELL):
            for x in range(CELL):
                if (2 * x - 15) ** 2 + (2 * y - 19) ** 2 <= (2 * r) ** 2:
                    img.putpixel((x, y), colour)
    for corner in ((0, 0), (15, 0), (0, 15), (15, 15)):
        img.putpixel(corner, (0, 0, 0, 0))
    fire = sprite("FIRE_LOOSE_A")
    img.alpha_composite(fire)
    return img


def main():
    img = icon()
    out = os.path.join(ROOT, "dist", "pc")
    big = [img.resize((s, s), Image.NEAREST) for s in SIZES]
    big[-1].save(os.path.join(out, "icon.png"), optimize=True)
    big[-1].save(os.path.join(out, "icon.ico"), sizes=[(s, s) for s in SIZES],
                 append_images=big[:-1])


if __name__ == "__main__":
    main()
