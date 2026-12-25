#!/usr/bin/env python3
"""png2bin -- asset converter for Someone Will Notice.

Tile format: each tile is 8x8 pixels stored as 8 bytes of bitmask,
one byte per row, **MSB = leftmost pixel**. Colour is not stored; it is applied
at blit time from a per-tile foreground/background pair. The format is
deliberately format-agnostic so it does not depend on the framebuffer's pixel
layout.

    tools/png2bin.py --placeholder -o assets/tiles.bin

--placeholder generates the procedural debug set: 256
tiles, each a bordered box containing its own index rendered as two hex digits
in a 3x5 micro-font. Reading the tile index straight off the screen is the
point -- a garbled blit is then legible as garbage rather than plausible.

The PNG path (converting assets/src/tiles.png) is NOT implemented.
It needs real source art, which Phase 0 does not have. It fails loudly rather
than silently emitting something that looks like a tileset: the failure
mode is a convincing-looking tiles.bin that renders as noise.
"""

import argparse
import sys

TILE_W = 8
TILE_H = 8
TILE_BYTES = 8
N_TILES = 256

# 3x5 hex digits, one string per row, '#' = set. Kept as art rather than as
# packed constants so a wrong glyph is visible in the diff.
HEX_GLYPHS = {
    0x0: ("###", "# #", "# #", "# #", "###"),
    0x1: (" # ", "## ", " # ", " # ", "###"),
    0x2: ("###", "  #", "###", "#  ", "###"),
    0x3: ("###", "  #", "###", "  #", "###"),
    0x4: ("# #", "# #", "###", "  #", "  #"),
    0x5: ("###", "#  ", "###", "  #", "###"),
    0x6: ("###", "#  ", "###", "# #", "###"),
    0x7: ("###", "  #", "  #", "  #", "  #"),
    0x8: ("###", "# #", "###", "# #", "###"),
    0x9: ("###", "# #", "###", "  #", "###"),
    0xA: ("###", "# #", "###", "# #", "# #"),
    0xB: ("## ", "# #", "###", "# #", "## "),
    0xC: ("###", "#  ", "#  ", "#  ", "###"),
    0xD: ("## ", "# #", "# #", "# #", "## "),
    0xE: ("###", "#  ", "###", "#  ", "###"),
    0xF: ("###", "#  ", "###", "#  ", "#  "),
}


def placeholder_tile(index):
    """One 8x8 tile: the index in hex, plus a bottom and right rule.

    Two 3x5 digits sit at columns 0-2 and 4-6, rows 1-5, with a one-pixel gap
    between them -- a full border box would leave only a 6x6 interior and the
    two digits would touch, which is unreadable at 8x8 and defeats the purpose.
    The rules on the bottom and right edges keep tile boundaries visible, so an
    off-by-one in the blitter shows as a broken grid rather than as a shift
    nobody notices.
    """
    hi = HEX_GLYPHS[(index >> 4) & 0xF]
    lo = HEX_GLYPHS[index & 0xF]
    rows = []
    for y in range(TILE_H):
        if y == TILE_H - 1:
            rows.append(0xFF)               # bottom rule
            continue
        bits = 0x01                          # right rule (column 7)
        if 1 <= y <= 5:
            for x, ch in enumerate(hi[y - 1]):
                if ch == "#":
                    bits |= 1 << (7 - x)         # columns 0..2
            for x, ch in enumerate(lo[y - 1]):
                if ch == "#":
                    bits |= 1 << (7 - (x + 4))   # columns 4..6
        rows.append(bits)
    return bytes(rows)


def build_placeholder():
    out = bytearray()
    for i in range(N_TILES):
        tile = placeholder_tile(i)
        assert len(tile) == TILE_BYTES
        out += tile
    return bytes(out)


def render_ascii(data, index):
    """Print one tile as text. The only way to check the packing by eye."""
    off = index * TILE_BYTES
    for y in range(TILE_H):
        byte = data[off + y]
        print("".join("#" if (byte >> (7 - x)) & 1 else "." for x in range(TILE_W)))


def main():
    ap = argparse.ArgumentParser(description="Someone Will Notice asset converter")
    ap.add_argument("--placeholder", action="store_true",
                    help="generate the procedural debug tileset")
    ap.add_argument("-o", "--output", help="output .bin path")
    ap.add_argument("--show", type=lambda s: int(s, 0), metavar="N",
                    help="print tile N as ASCII after generating")
    ap.add_argument("source", nargs="?", help="source PNG (not implemented)")
    args = ap.parse_args()

    if not args.placeholder:
        sys.stderr.write(
            "png2bin: the PNG path is not implemented -- there is no source art "
            "yet.\nUse --placeholder for the Phase 0 debug set.\n")
        return 2
    if not args.output:
        sys.stderr.write("png2bin: -o/--output is required\n")
        return 2

    data = build_placeholder()
    with open(args.output, "wb") as fh:
        fh.write(data)
    print("wrote %s: %d tiles x %d bytes = %d bytes"
          % (args.output, N_TILES, TILE_BYTES, len(data)))
    if args.show is not None:
        print("tile 0x%02X:" % args.show)
        render_ascii(data, args.show)
    return 0


if __name__ == "__main__":
    sys.exit(main())
