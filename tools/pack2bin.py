#!/usr/bin/env python3
"""pack2bin -- Kenney pack extraction for Someone Will Notice.

Extracts named 16x16 tiles from the CC0 Kenney spritesheets (17px stride:
16px tile + 1px margin), quantises them onto the frozen
master palette (see MASTER below; changes are table edits with diffs), and
emits assets/sprites16.bin:

    magic   "TW16"
    u16le   tile count
    u16le   palette entry count (0 means 32 -- see below)
    32 x u32le ARGB palette entries (index 31 reserved: transparent)
    per tile: 256 bytes, one palette index per pixel, row-major

Index 31 means "draw nothing"; the cell background shows through. The
format is palettised because the discipline is then mechanical: a pixel
cannot hold a colour outside the master set.

The 32 here is the current table size, not a design ceiling. The figure
of 32 colours is a per-sprite convention (Celeste's player character is twelve
colours, one sprite), not a limit on a whole game. A byte indexes 256, so
raising PAL_MAX costs nothing per tile (256 bytes either way) and grows this
table from 128 bytes to 1024; transparent can stay at index 31, so no format
change is needed. PAL_MAX is deliberately left at 32: spending the headroom
is separate work. What actually binds, ranked: ~16 colours PER SPRITE;
SEPARATION between colours a player must tell apart, especially in luminance
(ambient light lifts blacks on a handheld LCD); and 6-8 rankable brightness
steps, which is measured on our own device rather than borrowed.

THE TILE CHOICES ARE THE TABLE BELOW -- which Kenney cells were taken is
provenance and lives in the tree, not in anyone's memory. Coordinates are
(sheet, col, row) counted from 0 at top-left, verified by eye against the
grid overlays this tool's `peek` mode generates.

Usage:
    tools/pack2bin.py peek  <sheet.png> <out.png>   # 2x zoom + grid marks
    tools/pack2bin.py build <packs-dir> -o assets/sprites16.bin [--proof p.png]
        # also writes src/render/sprite_ids.h (override with --ids)

The packs dir needs the zips extracted beside themselves as <name>-x/ (see
.gitignore); `unzip X.zip -d X-x` for each.

Pure stdlib: the shipped PNGs are 8-bit RGBA non-interlaced, decoded here
directly. Fails loudly on anything else, since the failure mode is a
convincing-looking bin that renders as noise.
"""

import argparse
import os
import struct
import sys
import zlib

import shoreart  # the rocky shore's ground tiles, generated
import peopleart  # every person, in the house style
import groundart  # the ground and the water, in the house style
import propart  # objects and props, in the house style
import uiart  # the screens' colours and the HUD's icons, in the house style

TILE = 16
STRIDE = 17          # 16px tile + 1px margin, per each pack's spritesheetInfo
TRANSPARENT = 31     # reserved index -- PINNED, see disk_index()
# PAL_MAX IS DERIVED FROM MASTER, further down. It was a literal 32 that had to
# agree with len(MASTER) by hand; the table then grew, and a size asserted
# in two places is the defect this file already carries a warning about.

# ---------------------------------------------------------------- PNG I/O --

def png_read(path):
    """Return (width, height, rows) for an 8-bit RGBA non-interlaced PNG."""
    with open(path, "rb") as f:
        data = f.read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        sys.exit(f"{path}: not a PNG")
    pos, w, h, idat = 8, 0, 0, b""
    while pos < len(data):
        ln, typ = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + ln]
        if typ == b"IHDR":
            w, h, depth, ctype, comp, filt, ilace = struct.unpack(
                ">IIBBBBB", body)
            if (depth, ctype, ilace) != (8, 6, 0):
                sys.exit(f"{path}: need 8-bit RGBA non-interlaced, "
                         f"got depth={depth} ctype={ctype} interlace={ilace}")
        elif typ == b"IDAT":
            idat += body
        elif typ == b"IEND":
            break
        pos += 12 + ln
    raw = zlib.decompress(idat)
    rowbytes = w * 4
    rows, prev = [], bytearray(rowbytes)
    p = 0
    for _y in range(h):
        ftype = raw[p]
        line = bytearray(raw[p + 1:p + 1 + rowbytes])
        p += 1 + rowbytes
        if ftype == 1:      # Sub
            for i in range(4, rowbytes):
                line[i] = (line[i] + line[i - 4]) & 0xFF
        elif ftype == 2:    # Up
            for i in range(rowbytes):
                line[i] = (line[i] + prev[i]) & 0xFF
        elif ftype == 3:    # Average
            for i in range(rowbytes):
                a = line[i - 4] if i >= 4 else 0
                line[i] = (line[i] + ((a + prev[i]) >> 1)) & 0xFF
        elif ftype == 4:    # Paeth
            for i in range(rowbytes):
                a = line[i - 4] if i >= 4 else 0
                b = prev[i]
                c = prev[i - 4] if i >= 4 else 0
                pp = a + b - c
                pa, pb, pc = abs(pp - a), abs(pp - b), abs(pp - c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 0xFF
        elif ftype != 0:
            sys.exit(f"{path}: unknown filter {ftype}")
        rows.append(bytes(line))
        prev = line
    return w, h, rows


def png_write(path, w, h, rows):
    """Write 8-bit RGBA rows (bytes of length w*4) as a PNG, filter 0."""
    def chunk(typ, body):
        return (struct.pack(">I", len(body)) + typ + body
                + struct.pack(">I", zlib.crc32(typ + body) & 0xFFFFFFFF))
    ihdr = struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)
    raw = b"".join(b"\x00" + r for r in rows)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr)
                + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


# ------------------------------------------------------------------- peek --

def peek(sheet, out):
    w, h, rows = png_read(sheet)
    zw, zh = w * 2, h * 2
    zrows = []
    for y in range(zh):
        src = rows[y // 2]
        line = bytearray()
        for x in range(zw):
            i = (x // 2) * 4
            line += src[i:i + 4]
        zrows.append(bytes(line))
    # Grid marks: cyan line at every tile boundary, red every 5th tile.
    for y in range(zh):
        line = bytearray(zrows[y])
        ty = (y // 2) % STRIDE
        for x in range(zw):
            tx = (x // 2) % STRIDE
            tcx, tcy = (x // 2) // STRIDE, (y // 2) // STRIDE
            if tx == 16 or ty == 16:
                red = (tcx % 5 == 4) if tx == 16 else (tcy % 5 == 4)
                line[x * 4:x * 4 + 4] = (b"\xFF\x00\x00\xFF" if red
                                         else b"\x00\xFF\xFF\xFF")
        zrows[y] = bytes(line)
    png_write(out, zw, zh, zrows)
    print(f"peek: {out} ({zw}x{zh}); red gridline after cols/rows 4,9,14,...")


# ------------------------------------------------------------------ build --

# (sheet-key, col, row) -> sprite name, in output order.  VERIFIED BY EYE
# against peek overlays; re-verify if a pack version ever changes.
SHEETS = {
    "world":   "Roguelike%20pack-x/Spritesheet/roguelikeSheet_transparent.png",
    "dungeon": "Roguelike%20Cave%20pack-x/Spritesheet/roguelikeDungeon_transparent.png",
    "char":    "Roguelike%20Characters%20pack-x/Spritesheet/roguelikeChar_transparent.png",
}

# STRIPPED COLOURS, per sprite name: source pixels in these sets become
# transparent at extraction. THE BADGE RECUT (carried production
# work): the pack's pickaxe tile bakes a dirt ground under the tool -- 217
# of 256 pixels in two flat dirt shades against ~39 of steel and handle,
# measured by colour census before choosing the set. Stripping the ground
# is adaptation, not authorship: every surviving pixel is Kenney's.
STRIP = {
    "BADGE_PICK": {0xB98B5E, 0xB18357},
}


# THE FROZEN MASTER PALETTE (one deliberated grey merge pass, then freeze).
# Twenty-six members, FIVE SLOTS FREE AND UNLABELLED --
# vegetation, props and screens claim them later by visible edits to this
# table, never by a quantiser's silent choice. The derive-per-build path is
# retired; this list IS the master, and changing it is a decision with a
# diff.
#
# THE CONSOLIDATION PASS, recorded beside its evidence (five grey merges,
# distances squared, sprites touched -- all to be rechecked on the device):
#   9EACAD -> A8B6B7  d2=300  (rock-grey, rock-grey-cracked)
#   B9C4C5 -> B1BEBF  d2=136  (rubble-grey-pile, both badges)
#   DFE3EC -> D6DBE6  d2=166  (water-edge top/nw/n2/ne trim)
#   878787 -> 82868F  d2=90   (pawn-tool-layer)
#   CCCCCC -> C5CBD9  d2=219  (pawn-tool-layer)
MASTER = [
    0xFF63C5CF, 0xFFB98B5E, 0xFF6DCED8, 0xFFA8B6B7, 0xFFD6DBE6,
    0xFFB1BEBF, 0xFF8ED4DB, 0xFFD9CAA9, 0xFF82868F, 0xFF757F7F,
    0xFFB4A78C, 0xFFE2D4B3, 0xFFE5C49D, 0xFF9D744E, 0xFFC8A480,
    0xFFC5CBD9, 0xFF8F673F, 0xFFAA8F6F, 0xFF908570, 0xFFAE72C2,
    0xFF725839, 0xFFCA9967, 0xFFA17D52, 0xFFB18357, 0xFFC29365,
    0xFFC193D0,
    # THE GREEN RAMP -- the first DESIGNED claim on the free slots (canonical
    # 32-sets get their economy from designed sharing, and this table was
    # accumulated; claims from here are ramps, not one sprite's private
    # shades). Four members, dark to light, the hue-shift convention at the ends
    # (shadow leans cool, highlight leans warm), ANCHORED on the camp
    # tent's measured dominant so the tent still reads: its four source
    # greens land at d2 = 106 / 0 / 9 / 211, all inside the bound, by
    # construction rather than luck. Every future vegetation tile
    # quantises to THIS ramp or argues for a table edit.
    0xFF2C7550,   # G1 shadow, cool-shifted
    0xFF4BA86D,   # G2 the anchor -- the tent's dominant, verbatim
    0xFF60B87E,   # G3 light
    0xFF7CC787,   # G4 highlight, warm-shifted
    # THE SHADOW MEMBER: the elevation package's faces and base shadows,
    # blue-leaning dark per the hue-shift convention. It took the last free
    # slot of the original 32.
    0xFF2A2E38,   # shadow, cool dark
    # ---- CHARACTER MEMBERS ----
    #
    # The 32-slot ceiling has no basis (the 32-colour figure is per sprite,
    # not per game), so the table can grow past it.
    #
    # SIX MEMBERS, and they are the MEASURED requirement of two sprites
    # rather than a guess: the composed colonist needs three and the leader
    # five, overlapping in two. Every one is past QUANT_MAX_D2 from the whole
    # existing table -- the nearest miss is 1602 against a bound of 400, so
    # none is a near-merge that snapping could have absorbed.
    0xFFC66527,   # tunic orange, mid      -- colonist body, leader trim
    0xFFB15C23,   # tunic orange, shade
    0xFFA35422,   # tunic orange, deep     -- also the base bodies' mouth line
    0xFF959595,   # robe grey, mid         -- the leader's value separation
    0xFFE9E9E9,   # robe near-white
    0xFFF7F7F7,   # robe highlight
    # ---- VEGETATION (the standing objects) ----
    # ONE MEMBER FOR BOTH PROPS. The sheet's tree and shrub come in green,
    # orange and TEAL variants; the teal pair needs this single colour while
    # the bright-green pair needs FOUR (88BD32/7BAD2C/73A228/648C32, d2 2949
    # to 5745). Teal was chosen for that and because it sits in the same cool
    # family as the existing G-members, which were authored for this game --
    # a tidal wetland reads cooler than a forest green.
    0xFF3D905B,   # foliage, cool mid-green
    # ---- FIRE, for the camp ----
    # The Kenney campfire's flame core. Four pixels per frame, and nothing
    # in the table is within reach of it (nearest CA9967 at d2 17514): a
    # flame without its yellow reads as a pile of orange sticks.
    0xFFFFD900,   # flame yellow
    # ---- THE BED UNDER WADING WATER ----
    # The ripple crests on the sand under water you can stand in. Cyan like
    # the pale water but a step brighter, so the crests carry structure
    # against the tinted fill; nearest member 'A' pale water at d2 1937.
    0xFFB4E6E8,   # ripple crest
]

# EVERYTHING ABOVE IS THE LEGACY TABLE: the Kenney picks and the art generated
# before the house style. They quantise and snap onto it ALONE, so growing the
# master below cannot silently recolour a sprite nobody redrew; each later
# wave moves its art onto the guide's colours and off this list.
LEGACY_N = len(MASTER)

# THE STYLE GUIDE'S 61 COLOURS, appended as exact
# members. New art names them (peopleart.PALETTE) and never snaps: a letter
# that is not exactly one of these fails the build.
MASTER += [0xFF000000 | c for c in peopleart.PALETTE.values()
           if (0xFF000000 | c) not in MASTER]

# A source colour farther than this (squared RGB distance) from EVERY master
# member is a TABLE DECISION, not a silent merge. Set just above the largest
# deliberated consolidation merge (300): anything the pass would not have
# accepted, the mechanism refuses.
QUANT_MAX_D2 = 400

# THE TABLE IS len(MASTER) COLOURS PLUS ONE HOLE. Index 31 is transparency and
# is PINNED: every sprite ever written encodes a transparent pixel as
# that byte, so the slot cannot move -- the table grows AROUND it. N colours
# therefore occupy N + 1 slots on disk.
#
# BELOW THE HOLE, MASTER POSITION AND DISK INDEX COINCIDE, which is why nothing
# needed this for the whole life of the 31-colour table: they were the same
# number. Above it they diverge by one, and a MASTER entry landing ON 31 would
# be a colour the renderer draws as nothing.
PAL_MAX = len(MASTER) + 1


def disk_index(master_i):
    """MASTER position -> on-disk palette index, stepping over TRANSPARENT."""
    return master_i if master_i < TRANSPARENT else master_i + 1


def palette_on_disk():
    """MASTER laid out by disk index, the transparent slot left empty."""
    out = []
    for slot in range(PAL_MAX):
        if slot == TRANSPARENT:
            out.append(0)
        else:
            out.append(MASTER[slot if slot < TRANSPARENT else slot - 1])
    return out


# ------------------------------------------------------------ the sprites --
#
# ONE ORDERED LIST, AND THE INDICES ARE GENERATED FROM IT. The atlas used to be
# emitted from six lists in a fixed interleaving (picks, generated, late picks,
# late generated, tail picks, tail generated) with the C side hand-copying
# every index into `#define SPR_*`; appending to the wrong list silently moved
# every later sprite, and it did so four times. Now a sprite's index is its
# position in `SPRITES`, and `build` writes `src/render/sprite_ids.h` from the
# same list, so the C names cannot drift from the atlas. Insert anywhere.
#
# Each entry is (NAME, source). NAME is the `SPR_` suffix the C code uses.
# Sources:
#   pick(sheet, col, row)       a Kenney cell, quantised onto MASTER
#                               (xform "ink": its edge outlined near-black)
#   gen([16 rows])              ASCII pixel art, letters from GEN_COLOURS
#   *tall(NAME, [32 rows])      a 16x32 figure: NAME_TOP then NAME_BOT
#   derive(NAME, fx)            a transform of an EARLIER entry's pixels
#
# GENERATED ART: colours map to the NEAREST MASTER member, so generation can
# never grow the table; every letter below is an exact member except the two
# ripple foams, which snap (they always have).
#   '.' transparent
GEN_COLOURS = {
    # the original generation set (ripples, bell, leader, tussock)
    "w": 0xFFE8FFFF, "c": 0xFF7ADCE0,          # foam, water cyan (snap)
    "L": 0xFFA8B6B7, "M": 0xFF82868F,          # rock light, cloth grey
    "D": 0xFF757F7F, "K": 0xFF2A2E38,          # cloth shade, shadow/outline
    "b": 0xFFE9E9E9, "s": 0xFFE5C49D,          # beard white, skin
    "t": 0xFFA17D52,                           # boots
    "g": 0xFF2C7550, "h": 0xFF3D905B, "j": 0xFF4BA86D,   # green ramp + teal
    # added with the facing sprites and props -- all existing MASTER members
    "G": 0xFF60B87E, "H": 0xFF7CC787,          # green ramp light, highlight
    "o": 0xFFC66527, "O": 0xFFB15C23,          # orange mid, shade
    "q": 0xFFA35422,                           # orange deep
    "r": 0xFF959595, "W": 0xFFF7F7F7,          # robe grey, white highlight
    "n": 0xFF725839, "N": 0xFF8F673F,          # dark brown, brown (hair, bark)
    "u": 0xFF9D744E, "v": 0xFFB98B5E,          # wood mid, wood light
    "x": 0xFFB18357, "y": 0xFFC8A480,          # wood, wood end-grain
    "Y": 0xFFCA9967, "z": 0xFFC29365,          # tan, tan shade
    "e": 0xFFE2D4B3, "f": 0xFFD9CAA9,          # sand light, sand
    "i": 0xFFB4A78C, "k": 0xFF908570,          # sand dark, warm grey
    "p": 0xFFD6DBE6, "P": 0xFFC5CBD9,          # pale steel, steel
    "B": 0xFFB1BEBF, "A": 0xFF8ED4DB,          # stone light, pale water
    "C": 0xFF63C5CF, "X": 0xFF6DCED8,          # water, water light
    "V": 0xFFAE72C2, "U": 0xFFC193D0,          # violet, light violet
    # added with the clay and reeds -- existing MASTER members
    "a": 0xFFAA8F6F, "F": 0xFFFFD900,          # clay light, flame yellow
    # the bed under wading water
    "R": 0xFFB4E6E8,                           # ripple crest
}


def pick(sheet, col, row, xform=None):
    return ("pick", sheet, col, row, xform)


def gen(rows):
    if len(rows) != TILE or any(len(r) != TILE for r in rows):
        sys.exit(f"gen: art must be 16x16, got {len(rows)} rows "
                 f"{sorted(set(len(r) for r in rows))}")
    return ("gen", rows)


def tall(name, rows):
    """A 16x32 figure as two stacked cells, TOP first."""
    if len(rows) != 2 * TILE:
        sys.exit(f"{name}: tall art must be 32 rows, got {len(rows)}")
    return [(name + "_TOP", gen(rows[:TILE])),
            (name + "_BOT", gen(rows[TILE:]))]


def derive(src, fx):
    return ("derive", src, fx)


def people(rows):
    """16x16 of peopleart's legend: every letter an EXACT master member."""
    if len(rows) != TILE or any(len(r) != TILE for r in rows):
        sys.exit("people: art must be 16x16")
    return ("people", rows)


def guide(rows, legend):
    """16x16 art whose letters `legend` names as style-guide colours
    (peopleart.PALETTE): every pixel an EXACT master member, nothing snaps.
    The ground art, and older generated art recoloured onto the
    guide's ramps."""
    if len(rows) != TILE or any(len(r) != TILE for r in rows):
        sys.exit("guide: art must be 16x16")
    for line in rows:
        for ch in line:
            if ch != "." and ch not in legend:
                sys.exit(f"guide: letter {ch!r} has no colour in its legend")
    return ("guide", rows, legend)


def lit_outline(rows, k="K", lit="M", outside=".ie"):
    """The guide's lit-side outline for props: an outline pixel that faces
    the light (the outside is above it or to its left) takes the ramp's mid
    step `lit`; the rest keep the dark `k`."""
    g = [list(r) for r in rows]
    for y, line in enumerate(rows):
        for x, ch in enumerate(line):
            if ch != k:
                continue
            up = rows[y - 1][x] if y > 0 else "."
            left = line[x - 1] if x > 0 else "."
            down = rows[y + 1][x] if y + 1 < TILE else "."
            right = line[x + 1] if x + 1 < TILE else "."
            if (up in outside or left in outside) and \
                    down not in outside and right not in outside:
                g[y][x] = lit
    return ["".join(r) for r in g]


def tall_people(name, rows):
    if len(rows) != 2 * TILE:
        sys.exit(f"{name}: tall art must be 32 rows, got {len(rows)}")
    return [(name + "_TOP", people(rows[:TILE])),
            (name + "_BOT", people(rows[TILE:]))]


def mirror(rows):
    """Left-right flip of ASCII art (RIGHT-facing -> LEFT-facing)."""
    return [r[::-1] for r in rows]


def grid_px(px, fx):
    """Transform a 256-entry pixel list: 'fliph', 'rot90' (clockwise),
    'rot270', 'rot180'."""
    g = [px[y * TILE:(y + 1) * TILE] for y in range(TILE)]
    if fx == "fliph":
        g = [row[::-1] for row in g]
    elif fx == "rot90":
        g = [[g[TILE - 1 - x][y] for x in range(TILE)] for y in range(TILE)]
    elif fx == "rot270":
        g = [[g[x][TILE - 1 - y] for x in range(TILE)] for y in range(TILE)]
    elif fx == "rot180":
        g = [row[::-1] for row in g[::-1]]
    else:
        sys.exit(f"unknown transform {fx}")
    return [p for row in g for p in row]


# ----------------------------------------------------------------- people --
#
# Every person -- colonists, the leader's staff, strangers (who wear the colonists'
# art), walking, working, the poses, asleep and dead -- is in
# tools/peopleart.py, drawn in the house style against the guide's palette.


# ------------------------------------------------------------------ props --


# ROCK. Loose rock is an OUTCROP, not a floor: a silhouette outlined like the
# figures, a light top (L) and a dark south face and east rim (D), cracks in
# D, and a sand-dark shadow (i) falling south-east. Nothing lighter than L,
# so it stays two tones plus outline.
#
# THE 4-NEIGHBOUR SET. A side with rock beyond it runs to the tile edge; an
# open side is inset by a wobbling profile whose two ENDS are fixed, so any
# two tiles that share an open side meet in an unbroken outline. Mask bits:
# N=1 E=2 S=4 W=8, set when that neighbour is rock. ROCK_A..C are the lone
# boulders (mask 0), ROCK_SOLID* the interior (mask 15), and
# ROCK_EDGE_<m>_<v> the rest, laid out so the code can index
#     SPR_ROCK_EDGE_1_A + (mask - 1) * 2 + v.
# A concave corner (two sides rock, the diagonal between them not) cannot be
# seen from the 4-mask: the code overlays ROCK_NOTCH_<corner> there.
ROCK_END_N, ROCK_END_E, ROCK_END_S, ROCK_END_W = 2, 2, 2, 2
ROCK_FACE = 3          # rows of dark south face above the bottom outline


def _rock_rng(seed):
    s = [seed * 2654435761 % 4294967296 or 1]

    def nxt(n):
        s[0] = (s[0] * 1103515245 + 12345) % 2147483648
        return (s[0] >> 8) % n
    return nxt


def _rock_profile(rnd, end):
    """16 insets for an open side: `end` at both ends, a slow bounded walk
    between (a step at most every other pixel, so the outline stays smooth)."""
    p = [end] * TILE
    v = end
    for t in range(2, TILE - 2):
        if t % 2 == 0:
            v = max(end, min(end + 2, v + rnd(3) - 1))
        p[t] = v
    p[2] = min(p[2], end + 1)
    p[TILE - 3] = min(p[TILE - 3], end + 1)
    return p


def rock_rows(mask, seed, lumps=2):
    rnd = _rock_rng(seed + mask * 97)
    n_open, e_open = not (mask & 1), not (mask & 2)
    s_open, w_open = not (mask & 4), not (mask & 8)
    pn = _rock_profile(rnd, ROCK_END_N)
    pe = _rock_profile(rnd, ROCK_END_E)
    ps = _rock_profile(rnd, ROCK_END_S)
    pw = _rock_profile(rnd, ROCK_END_W)

    def inside(x, y):
        if not (0 <= y < TILE):
            return (y < 0 and not n_open) or (y >= TILE and not s_open)
        if not (0 <= x < TILE):
            return (x < 0 and not w_open) or (x >= TILE and not e_open)
        dn = y - pn[x] if n_open else 99
        ds = (TILE - 1 - ps[x]) - y if s_open else 99
        dw = x - pw[y] if w_open else 99
        de = (TILE - 1 - pe[y]) - x if e_open else 99
        if min(dn, ds, dw, de) < 0:
            return False
        for a, b in ((dn, dw), (dn, de), (ds, dw), (ds, de)):
            if a + b < 2:
                return False
        return True

    g = [["." for _ in range(TILE)] for _ in range(TILE)]
    for y in range(TILE):
        for x in range(TILE):
            if inside(x, y):
                edge = not all(inside(x + dx, y + dy) for dx, dy in
                               ((1, 0), (-1, 0), (0, 1), (0, -1)))
                if edge:
                    g[y][x] = "K"
                elif s_open and not inside(x, y + ROCK_FACE):
                    g[y][x] = "D"
                elif e_open and not inside(x + 2, y):
                    g[y][x] = "D"
                else:
                    g[y][x] = "L"
            elif inside(x, y - 1) or inside(x - 1, y - 1):
                g[y][x] = "i"
    # LUMPS: embedded stones with a shaded lower-right crescent and a dark
    # crevice under it, so the top reads as weathered boulders fused into one
    # mass instead of a flat slab. Kept off the tile border so neighbouring
    # tiles never disagree at a seam.
    for _ in range(lumps):
        cx, cy = 3 + rnd(10), 3 + rnd(9)
        rx, ry = 3 + rnd(3), 2 + rnd(2)

        def inl(x, y):
            return ((x - cx) * ry) ** 2 + ((y - cy) * rx) ** 2 <= (rx * ry) ** 2
        for y in range(2, TILE - 2):
            for x in range(2, TILE - 2):
                if g[y][x] != "L" or not inl(x, y):
                    continue
                if not inl(x + 1, y + 1) and y >= cy and x >= cx - rx // 2:
                    g[y][x] = "K"
                elif not (inl(x + 1, y + 1) and inl(x + 2, y + 2)) \
                        and y >= cy - 1:
                    g[y][x] = "D"
    return ["".join(r) for r in g]


# ONE TILE WIDE, ROCK IS BROKEN BLOCKS, not rock_rows' fused slab: two cells
# of that, one above the other, stood between the trees like a gravestone. By
# mask, down the screen: 4 the top end, low in its cell and split; 5 the run
# between; 1 the foot, wide, with fallen stones and moss in the damp. Across
# it: 2 the west end, 10 the run, 8 the east end. At a shared edge they are as
# wide as rock_rows' own sides, so these join any piece.
ROCK_STEMS = {
    4: ([
        "................",
        "................",
        "................",
        "................",
        ".........KKKK...",
        "........KLLLMK..",
        "...KKKK.KLLMDK..",
        "..KLLLLKKLMMDKK.",
        ".KLLLLLMKMDDKLMK",
        ".KLLLLMDKKKKLLMK",
        "KLLLLMMDKLLLLMDK",
        "KLLMMMDKLLLLLMDK",
        "KMMDDKKLLLLLMDK.",
        ".KKKKLLLLLLMMDK.",
        "..KLLLLLLLMMDK..",
        "..KLLLLLLLMDDK..",
    ], [
        "................",
        "................",
        "................",
        "................",
        "................",
        "...KKKKK........",
        "..KLLLLMK.KKK...",
        ".KLLLLLMDKLLLKK.",
        ".KLLLLMMDKLLLLMK",
        ".KLLMMMDKLLLLLMK",
        ".KMMDDDKKLLLLMDK",
        "KLKKKKLLKMMMMDDK",
        "KLLLLLLLLKDDDDK.",
        ".KLLLLLLLLKKKK..",
        "..KLLLLLLLLMDK..",
        "..KLLLLLLLMDDK..",
    ]),
    5: ([
        "..KLLLLLLLMDDK..",
        "..KLLLLLLMMDDK..",
        ".KLLLLMMMMDDKKK.",
        "KLLLLMMDDDKKLLMK",
        "KLLLMDDKKKLLLLMK",
        "KLMMDKKLLLLLLMDK",
        "KMDDKLLLLLLLLMDK",
        ".KKKLLLLLLLMMDDK",
        "..KKMLLLLMMDDDK.",
        ".KLLKMMMDDDKKK..",
        "KLLLLKKKKKKLLMK.",
        "KLLLLLLLLLLLLMDK",
        "KLLLLLLLLLLMMDDK",
        ".KLLLLLLLLMMDDK.",
        "..KLLLLLLLMMDK..",
        "..KLLLLLLLMDDK..",
    ], [
        "..KLLLLLLLMDDK..",
        "..KLLLLLMMDDDK..",
        "..KKMMMMDDKKKKK.",
        ".KLLKKKKKKLLLLMK",
        "KLLLLLMKLLLLLLMK",
        "KLLLLMMKLLLLLMDK",
        "KLLMMMDKKMMMMDDK",
        "KMMDDDKLLKDDDKK.",
        ".KKKKKLLLLKKK...",
        "..KLLLLLLLLLMK..",
        ".KLLLLLLLLLLMDK.",
        ".KLLLLLLLLLMMDK.",
        ".KLLLLLLLLMMDDK.",
        "..KLLLLLLLMMDK..",
        "..KLLLLLLLMMDK..",
        "..KLLLLLLLMDDK..",
    ]),
    1: ([
        "..KLLLLLLLMDDK..",
        "..KLLLLLMMDDKKK.",
        ".KKKMMMDDDKKLLMK",
        "KLLLKKKKKKLLLLMK",
        "KLLLLMKLLLLLLMDK",
        "KLLLLMDKLLLLMMDK",
        "KLLLMMDKLLLMMDDK",
        "KLMMMDDKMMMMDDK.",
        "KMMDDDKKKDDDDKKK",
        ".KDDDKKLLKKKKLMK",
        "ggKKKKLLLMKigKDK",
        ".GgGgKMMMDKgGKKi",
        "..iiGGKKKKGGii..",
        "....iiiiiiii....",
        "................",
        "................",
    ], [
        "..KLLLLLLLMDDK..",
        "..KLLLLLLMMDDK..",
        ".KLLLLMMMDDDKK..",
        "KLLLMMMDDKKKLLK.",
        "KLLMMDDKKLLLLLMK",
        "KMMDDKKLLLLLLMMK",
        "KDDKKLKLLLLLMMDK",
        ".KKLLMKKLMMMMDDK",
        ".KLLLMMDKMDDDDK.",
        "KLLLMMDDKKKKKKg.",
        "KMMMDDDKgKLMKgGg",
        ".KDDDKKgGKMDKGGi",
        "gGKKKGGGiiKKii..",
        ".iiiiiiiiiii....",
        "................",
        "................",
    ]),
    2: ([
        "................",
        "................",
        ".......KKKKKKKKK",
        "....KKKLLLLLLLLL",
        "...KLLMKLLLLLLLL",
        "..KLLLMKLLLLLLLL",
        ".KLLLLMDKLLLLLLL",
        ".KLLLMMDKMLLLLLL",
        "KLLLMMDDKKMMMLLL",
        "KLMMDDDKLLKMMMML",
        "KMDDDDKKLLMKDDDD",
        ".KDDDKgKMMDKDDDD",
        "gGKKKgGgKDKDDDDD",
        ".GgGGiiGGKKKKKKK",
        "..iiiiiiiiiiiiii",
        "................",
    ], [
        "................",
        "................",
        "...........KKKKK",
        "..KKKKKK..KLLLLL",
        ".KLLLLLMKKLLLLLL",
        ".KLLLLLMKLLLLLLL",
        "KLLLLLMMKLLLLLLL",
        "KLLLLMMDKLLLLLLL",
        "KLLMMMDDKMLLLLLL",
        "KMMMDDDKKKMMMLLL",
        ".KDDDDKLLMKDDDDD",
        ".gKKKKKLMMDKDDDD",
        "gGgGgKMMDDKDDDDD",
        "..GGGGKKKKKKKKKK",
        "...iiiiiiiiiiiii",
        "................",
    ]),
    8: ([
        "................",
        "................",
        "KKKKKKK.........",
        "LLLLLLLKKK......",
        "LLLLLLLKLLK.....",
        "LLLLLLMKLLLK....",
        "LLLLLMMKLLLMK...",
        "LLLLLMDKLLLLMK..",
        "LLLMMDKLLLLLMDK.",
        "LMMDDKKLLLLMMDK.",
        "DDDDKLLKMMMMDDK.",
        "DDDKLLMDKDDDDK..",
        "DDDKMMDKgKKKKGg.",
        "KKKKKKKGGiiGGGi.",
        "iiiiiiiiiiiiii..",
        "................",
    ], [
        "................",
        "................",
        "KKKKK...........",
        "LLLLLK..KKKK....",
        "LLLLLLKKLLLMK...",
        "LLLLLLKLLLLLMK..",
        "LLLLLMKLLLLLMDK.",
        "LLLLMMKLLLLMMDK.",
        "LLLMMDKLLMMMDDK.",
        "LMMDDKKKMMDDDK..",
        "DDDDKLLMKDDDKK..",
        "DDDKLLLMDKKKLMK.",
        "DDDKLMMDDKGKMDKg",
        "KKKKKKKKKGgGKKGg",
        "iiiiiiiiiiiiii..",
        "................",
    ]),
    10: ([
        "................",
        "................",
        "KKKK.....KKKKKKK",
        "LLLLKKKKKLLLLLLL",
        "LLLLMKLLLLLLLLLL",
        "LLLMMKLLLLLLLLLL",
        "LLLMDKLLLLLMKLLL",
        "LLMMDKLLLLMMKLLL",
        "LMMDKLLLLLMDKMLL",
        "MMDDKLLLMMMDKKMM",
        "DDDDKMMMMDDDDKDD",
        "DDDDDKKDDDDDDKDD",
        "DDDDDDDKDDDDKDDD",
        "KKKKKKKKKKKKKKKK",
        "iiiiiiiiiiiiiiii",
        "................",
    ], [
        "................",
        "................",
        "KKKKKKK....KKKKK",
        "LLLLLLLKKKKLLLLL",
        "LLLLLLLLLKLLLLLL",
        "LLLLLLLLMKLLLLLL",
        "LLLKLLLLMKLLLLLL",
        "LLMKLLLMMDKLLLLL",
        "LLMDKLMMMDKMLLLL",
        "LMMDDKMMDDKKMMML",
        "DDDDDKDDDDDKDDDD",
        "DDDDKDDDDDDKDDDD",
        "DDDKDDDDDDKDDDDD",
        "KKKKKKKKKKKKKKKK",
        "iiiiiiiiiiiiiiii",
        "................",
    ]),
}


def rock_piece(mask, i):
    if mask in ROCK_STEMS:
        return ROCK_STEMS[mask][i]
    return rock_rows(mask, 3 + i)


def rock_notch(corner):
    """Concave corner overlay: sand in the corner, outline where the two
    neighbouring open sides' outlines meet, face and shadow continued."""
    g = [["." for _ in range(TILE)] for _ in range(TILE)]
    xk = TILE - 1 - ROCK_END_E if "E" in corner else ROCK_END_W
    if "N" in corner:
        yk = ROCK_END_N
        ys = range(0, yk + 1)
    else:
        yk = TILE - 1 - ROCK_END_S
        ys = range(yk - ROCK_FACE, TILE)
    xs = range(xk, TILE) if "E" in corner else range(0, xk + 1)
    for y in ys:
        for x in xs:
            beyond_x = x > xk if "E" in corner else x < xk
            beyond_y = y < yk if "N" in corner else y > yk
            if beyond_x and beyond_y:
                shade = "N" not in corner and y == yk + 1
                g[y][x] = "i" if shade else "e"
            elif (x == xk and (beyond_y or y == yk)) or (y == yk and beyond_x):
                g[y][x] = "K"
            elif "S" in corner and y < yk and beyond_x:
                g[y][x] = "D"
    return ["".join(r) for r in g]


RUBBLE_STONES = [
    "................",
    "................",
    "................",
    "................",
    "..........KK....",
    ".........KLLK...",
    "..KKK....KDDKi..",
    ".KLLLK....KKi...",
    ".KLLDDK...ii....",
    "..KDDKi......KK.",
    "...KKi..KKK.KLDK",
    "....i..KLLLK.KKi",
    "......KLLLDDK.i.",
    "......KDDDDKi...",
    ".......KKKKi....",
    "........iii.....",
]


# ------------------------------------------------ the flats: clay and reeds --
#
# Built on one rule so they sit with the trees and rocks: an object gets the
# near-black outline on its silhouette (_outline), and ground-level things
# (clay showing through sand, wrack) get none, only a sand-dark rim.

def _outline(rows, k="K", keep="i"):
    """Outline a drawing: every transparent pixel 4-adjacent to a painted one
    (a sand-dark shadow pixel `keep` does not count) becomes `k`."""
    h, w = len(rows), len(rows[0])
    g = [list(r) for r in rows]
    for y in range(h):
        for x in range(w):
            if rows[y][x] != ".":
                continue
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                nx, ny = x + dx, y + dy
                if (0 <= nx < w and 0 <= ny < h
                        and rows[ny][nx] not in (".", keep, k)):
                    g[y][x] = k
                    break
    return ["".join(r) for r in g]


# CLAY BEDS: grey-brown clay showing through the sand in patches, a sand-dark
# rim where the sand thins over it, shade on the lower edge. Flat on the
# ground, no outline, so a bed reads as ground and not as a thing standing.
CLAY_BED_A = [
    "................",
    "..iiiii.........",
    ".ikkkaaaii......",
    "ikkkkkkkkai.....",
    "ikkkkkkkkkai....",
    ".iDkkkkkkkki....",
    "..iDDkkkkkDi....",
    "....iiDDDDi.....",
    "......iiii...ii.",
    "...........ikkai",
    "..........ikkkki",
    ".ii.......iDkkDi",
    "ikai.......iDDi.",
    "iDki........ii..",
    ".ii.............",
    "................",
]
CLAY_BED_B = [
    "................",
    ".......iii......",
    "..iii.ikkai.....",
    ".ikkaikkkkkii...",
    ".ikkkkkkkkkkai..",
    "..iDkkkkkkkkkki.",
    "...ikkkkaakkkDi.",
    "..ikkkkkkkkkDi..",
    ".ikkkkkkkkkkki..",
    ".iDkkkDDkkkkkai.",
    "..iDDiiiDkkkkki.",
    "...ii...iDDkDi..",
    "..........iDi...",
    "...........i....",
    "................",
    "................",
]
CLAY_BED_C = [
    "................",
    "..........iii...",
    "......iiiikkai..",
    "....iikkkkkkki..",
    "..iikkkkkDDDi...",
    ".ikkkkDDDii.....",
    "..iDDDii........",
    "...ii.......ii..",
    "..........iikai.",
    "......iiiikkkki.",
    "....iikkkkkkDi..",
    "..iikkkkaDDDi...",
    ".ikkkkDDDii.....",
    ".iDDDii.........",
    "..ii............",
    "................",
]
# A DUG PIT: a ragged hole cut into the wet clay, seen from above and in
# front like the rocks -- the far lip catching the light, the far wall below
# it in shadow, a dull muddy puddle in the bottom, the near lip a lit edge of
# clay, the spoil heaped at one side. No outline and no even rim: an outlined
# oval full of water read as a tub. SILTING: the same hole half filled with
# smooth grey silt, only a sliver of the far wall still open.
CLAY_PIT = [
    "................",
    "................",
    "................",
    "...aaaa.........",
    "..aKKKKaaaa.....",
    ".aKKKKKKKKKa....",
    "kKKKKKKKKKKKa...",
    "kKKnnnnKKKKKKk..",
    "ikKnnnnDDDnKnk..",
    ".kKnnDDkkannkaa.",
    ".ikKnakkannnakk.",
    "..ikKnnannkkDDD.",
    "...ikKnnkkiinnn.",
    "....ikkkii..iii.",
    ".....iii........",
    "................",
]
CLAY_PIT_SILTING = [
    "................",
    "................",
    "................",
    "...aaaa.........",
    "..aKKKKaaaa.....",
    ".aKnnnnKKKKa....",
    "kKnDDDDnnnnKa...",
    "knDkkkkDDDDnKk..",
    "ikDkkkkkkkkDnk..",
    ".kDkkkkkkkkkkaa.",
    ".ikDkkkkkkaaakk.",
    "..ikDkkkaakkDDD.",
    "...ikDaakkiinnn.",
    "....ikkkii..iii.",
    ".....iii........",
    "................",
]


# ------------------------------------------------- chunk A: the flats feed you --


# --------------------------------- the fire, the water, and the marked staff --
#
# THREE THINGS THAT WERE WEARING ANOTHER THING'S CLOTHES: in each case the
# borrowing hid a rule the player has to be able to see.


# A seep is ground, not a vessel. Fresh water welling out of higher
# ground into a damp hollow. The first one was a round cyan pool inside a dark
# rim with a runnel leaving it, and on the device it read as a glass bottle: a
# closed outline and a neck make an OBJECT. So there is no outline and no
# closed edge anywhere. The ground darkens in a ragged patch THREE CELLS
# ACROSS that dithers out into the sand, darkest where the water comes up and
# reaching further downhill (down the sheet) than up, the way seepage fans.
# The water lies open in the middle and moss stands thick round it, because
# moss is what says the water is sweet (_seep_heart below).
#
# THE PATCH IS DRAWN AS ONE 48x48 FIELD AND CUT INTO NINE CELLS: the seep's
# own cell (SEEP / SEEP_SPOILED) and eight halo pieces the neighbours draw on
# their ground, SEEP_HALO_N + dir in draw order N NE E SE S SW W NW.
#
# KEPT APART FROM ITS NEIGHBOURS ON PURPOSE. Wading water draws ripple CRESTS
# ('R', horizontal runs), so there is none here. The wash is a pale-steel checker along the water's edge, so no 'p'. The
# damp ramp darkens whole cells evenly, so this dark is mottled, round and
# carries blue and green at its heart.
def _seep_field():
    import math
    n = 3 * TILE
    g = [["." for _ in range(n)] for _ in range(n)]
    cx = cy = n / 2.0
    state = [0x5EE9]

    def rnd():
        # a fixed LCG, so the art is the same on every build
        state[0] = (state[0] * 1103515245 + 12345) & 0x7FFFFFFF
        return (state[0] >> 8) / float(1 << 23)

    for y in range(n):
        for x in range(n):
            dx = x + 0.5 - cx
            dy = y + 0.5 - cy
            th = math.atan2(dy, dx)
            r = 12.5 + 1.5 * math.sin(3 * th + 2.6) + 1.0 * math.sin(5 * th + 0.7)
            if dy > 0:
                # seepage runs a little further downhill, and ends round: let
                # out as far as it once was, it was a grey spike on the sand
                r += (12.3 - r) * min(1.0, dy / 9.0)
                dy *= 0.76
            else:
                dy *= 1.15
            d = math.hypot(dx, dy) / r
            v = rnd()
            if d < 0.42:
                g[y][x] = "i" if v < 0.22 else "k"
            elif d < 0.68:
                g[y][x] = "k" if v < 0.30 else "i"
            elif d < 1.0:
                if v < 0.85 * (1.0 - (d - 0.68) / 0.32):
                    g[y][x] = "i"
    return g


def _seep_cells(g, marks):
    g = [row[:] for row in g]
    for x, y, c in marks:
        g[y][x] = c
    cells = []
    for gy in range(3):
        for gx in range(3):
            cells.append(["".join(g[gy * TILE + y][gx * TILE:(gx + 1) * TILE])
                          for y in range(TILE)])
    return cells


# THE HEART: open water in a ragged hollow, bright where it catches the sky,
# and what stands round it says which water it is. Fresh: moss and young grass,
# the greenest thing on the shore. SPOILED: the same pool gone dull and dark, an
# unbroken white crust of dried salt round it, the moss dead brown outside
# that. A broken crust read as gravel. A seep used
# to be a few beads in the mud, and a new player took one for a stain on the
# sand, stood beside it and died of thirst (2026-12-24). No rim and no even
# edge: it must not look held by anything.
def _seep_heart(fresh):
    import math
    n = 3 * TILE
    marks = []
    state = [0x71DE]

    def rnd():
        state[0] = (state[0] * 1103515245 + 12345) & 0x7FFFFFFF
        return (state[0] >> 8) / float(1 << 23)

    for y in range(n):
        for x in range(n):
            dx = x + 0.5 - n / 2.0
            dy = (y + 0.5 - n / 2.0) * 1.22
            th = math.atan2(dy, dx)
            r = (14.3 + 1.7 * math.sin(3 * th + 0.9) + 1.3 * math.sin(5 * th + 2.1)
                 + 0.7 * math.sin(9 * th))
            d = math.hypot(dx, dy) / r
            v = rnd()
            c = None
            if d < 0.58:                       # the water
                glint = math.sin(x * 0.55 + y * 0.9) + math.sin(y * 0.7 - x * 0.2)
                if fresh:
                    # Paler than any sea, shoaling to it at the side, with the
                    # sky in it: surf, which the night leaves alone.
                    c = "R" if d < 0.42 + 0.10 * v else "A"
                    if glint > 0.75:
                        c = "s" if d < 0.50 else "R"
                    if glint > 1.35 and d < 0.46:
                        c = "S"
                else:                          # the same pool, gone dull
                    c = "C" if glint < 0.9 else "X"
                    if d > 0.50 or v < 0.05:
                        c = "b" if v < 0.30 else "D"
            elif d < 0.70 and fresh:           # its wet edge
                c = "g" if v < 0.45 else ("h" if v < 0.75 else "A")
            elif d < 0.80 and not fresh:       # a crust of salt, unbroken
                c = "b" if (x - y * 2) % 7 == 0 or v < 0.12 else "W"
            elif d < 1.0:                      # what grows, or what is left
                if fresh:
                    if v < 0.98 - 0.5 * (d - 0.70):
                        # deep green against the water, new growth outside it
                        lit = 0.14 if d < 0.86 else 0.40
                        c = ("e" if v < lit * 0.35 else "G" if v < lit
                             else "j" if v < 0.62 else "g")
                elif v < 0.92 - 0.9 * (d - 0.80):
                    c = "n" if v < 0.40 else ("N" if v < 0.78 else "b")
            elif d < 1.22 and v < 0.20:        # tufts, dead ones, further out
                c = "j" if fresh else "N"
            if c is not None:
                marks.append((x, y, c))
    return marks


_SEEP_FIELD = _seep_field()
_SEEP_FRESH = _seep_cells(_SEEP_FIELD, _seep_heart(True))
_SEEP_SOUR = _seep_cells(_SEEP_FIELD, _seep_heart(False))
SEEP = _SEEP_FRESH[4]
SEEP_SPOILED = _SEEP_SOUR[4]
# The halo, N NE E SE S SW W NW -> field cell (gx + 3 * gy), for each state:
# the green round the one and the salt round the other are most of what tells
# them apart from a distance.
SEEP_HALO = [_SEEP_FRESH[i] for i in (1, 2, 5, 8, 7, 6, 3, 0)]
SEEP_SALT = [_SEEP_SOUR[i] for i in (1, 2, 5, 8, 7, 6, 3, 0)]

# A rocky shore's boulders and cliff. Its wrack, kelp, bare
# rock, gullies and pools are generated in tools/shoreart.py from real shore
# photographs. Boulders sit at the cliff foot: rounded, lit from the top left,
# K outlined, on dark shingle. The cliff is craggy and a step darker than the
# boulders so the two part at the far zoom: blocks lit M at the top left, D
# bodies, K fissures (stacked even courses read as a built wall).
BOULDER_A = [
    "DKKKKDkDDKKKKKDD",
    "KBBLLKDDKBLLLMKD",
    "KBLLLMKDKLLLMMKD",
    "KLLLMMKDKLMMMDKD",
    "KLMMMDKDDKMMDKDk",
    "DKKDDKDkDDKKKDDD",
    "DDKKDDKKKKKDDkDD",
    "kDKBLKBLLLMKDDDD",
    "DKBLLKLLLLMMKDKK",
    "DKLLMKLLMMMMKKBL",
    "DKLMDKKMMMMDKKLL",
    "DDKKKDDKKKKKDKLM",
    "KKKKDkDDkDDDDKMD",
    "BLLMKDDKKKKDDDKK",
    "LLMDKDKBLLMKDkDD",
    "KKKKDDKLLMMDKDDD",
]
BOULDER_B = [
    "DDDKKKKKDDDkDDDD",
    "DDKBBLLMKDDKKKDD",
    "DKBLLLMMMKDKBLKD",
    "DKLLLMMMDKDKLMKD",
    "DKLLMMMDDKDDKKDD",
    "DDKMMMDDKDkDDDDK",
    "kDDKKKKKDDDKKKKB",
    "DDDDDkDDDDKBLLMK",
    "DKKKDDDDDKBLLMMK",
    "KBLLKDDkDKLLMMDK",
    "KLLMKDDDDKLMMDKD",
    "DKKKDDKKDDKKKKDD",
    "DDDDDKBLKDDDDDDk",
    "DkDDDKLMKDDKKKDD",
    "DDDDDDKKDDKBLMKD",
    "DDKKDDDDDDKKKKDD",
]
CLIFF_A = [
    "DDMMDKDDMMMDKDDD",
    "DMMDDKDMMDDDKDDD",
    "MMDDDKMMDDDDKKDD",
    "MDDDDKKDDDDDKMDD",
    "DDDDKKDKKKKKKMMD",
    "DDDKKMMDDDKKMMDD",
    "KKKKMMDDDDKMMDDD",
    "DMKMMDDDDDKMDDDD",
    "MMKMDDDDDKKDDDDK",
    "MDKDDDDKKKDKKKKK",
    "DDKKDDKKMMDDDKMM",
    "DDKKKKKMMDDDDKMD",
    "KKMMDDKMDDDDDKDD",
    "KMMDDDKDDDDDKKDD",
    "KMDDDDKKDDKKKDDD",
    "KKDKKKKKKDKKKKKK",
]
CLIFF_B = [
    "DKKDDDDKMMKMDDDD",
    "KKDKKKKKMDKDDDDK",
    "MMDDDKMMDDKKDDKK",
    "MDDDDKMDDDKKKKKM",
    "DDDDDKDDKKMMDDKM",
    "DDDDKKDDKMMDDDKD",
    "DDKKKDDDKMDDDDKK",
    "KDKKKKKKKKDKKKKK",
    "MMMDKDDDDDMMDKDD",
    "MDDDKDDDDMMDDKDM",
    "DDDDKKDDMMDDDKMM",
    "DDDDKMDDMDDDDKKD",
    "KKKKKMMDDDDDKKDK",
    "DDKKMMDDDDDKKMMD",
    "DDKMMDDDKKKKMMDD",
    "DDKMDDDDDMKMMDDD",
]
# ---- the ground's legends --------------------------------------
#
# Older generated ground art whose drawing stands, recoloured onto the style
# guide's ramps: each letter names a guide colour, exactly. Outcrops and the
# strandline's twigs take the lit-side outline (lit_outline).
ROCK_LEG = {"K": "stone1", "M": "stone3", "L": "stone4", "D": "stone2",
            "i": "sand1", "e": "sand2", "g": "green3", "G": "green2"}
BOULDER_LEG = {"K": "stone0", "M": "stone3", "L": "stone4", "B": "stone5",
               "D": "stone1", "k": "mud2"}
CLIFF_LEG = {"K": "stone0", "M": "stone3", "D": "stone2"}
# the rocky shore (tools/shoreart.py): wrack olive-brown over wet grey rock,
# kelp dark and glossy with dark water between (not the old bright cyan),
# bare rock pale with barnacle crusts
_WRACK_LEG = {"K": "mud0", "L": "stone4", "M": "stone2", "D": "stone1",
              "x": "ochre2", "h": "green3", "n": "wood1", "t": "ochre1",
              "N": "wood2"}
SHORE_LEG = {
    "WRACK": _WRACK_LEG,
    "KELP": {"C": "sea1", "K": "mud0", "n": "wood1", "x": "ochre1",
             "u": "wood3", "N": "wood2"},
    "BARE": {"D": "stone1", "M": "stone2", "n": "wood1", "K": "stone1",
             "W": "stone5", "b": "stone4", "p": "stone4", "P": "stone3",
             "L": "stone3", "B": "stone3"},
    "GULLY": dict(_WRACK_LEG, X="sea3", C="sea2", k="mud2", i="mud3"),
    "POOL": dict(_WRACK_LEG, P="stone4", B="stone5", R="sea5", A="sea4",
                 X="sea3"),
}
# the seep's damp hollow: damp mud, beads of water, moss;
# spoiled, salt crust and dead weed
SEEP_LEG = {"i": "mud3", "k": "mud2", "h": "green1", "g": "green2",
            "j": "green3", "G": "green4", "C": "sea2", "X": "sea3",
            "A": "sea4", "N": "ochre0", "n": "wood1", "D": "mud1",
            "b": "stone5", "W": "bone", "M": "stone2",
            "R": "sea5", "s": "sea6", "S": "surf", "e": "green5"}
CLAY_LEG = {"i": "sand1", "k": "stone2", "a": "stone3", "D": "stone1",
            "K": "mud0", "n": "mud1"}


def _shore(name, rows):
    return guide(rows, SHORE_LEG[name.split("_")[0]])


def _ground(name, rows):
    return guide(rows, groundart.LEGEND)


SPRITES = [
    # PEOPLE: walking (tools/peopleart.py). Order is load-bearing, checked
    # in write_ids: SPR_<WHO>_D_STAND_TOP + dir*10 + frame*2 + half, frame 0
    # STAND, 1..4 the walk (contact, passing, contact, passing).
    *[cell for name, rows in peopleart.walk_sprites()
      for cell in tall_people(name, rows)],
    # THE HUD (tools/uiart.py): the arrows toward an off-screen
    # shout (EDGE_ARROW_R D L U), the tide dial's eighths, the leader's need
    # icons (HUNGER WARMTH REST in a run SPR_NEED_HUNGER + k indexes; THIRST
    # after them, not a fourth NEED), and the title screen's shore.
    *[(name, _ground(name, rows)) for name, rows in uiart.sprites()],
    # ROCK OUTCROPS: see rock_rows. Order is load-bearing (the code indexes
    # the EDGE run and the NOTCH run arithmetically).
    ("ROCK_SOLID",   guide(lit_outline(rock_rows(15, 5, lumps=3)), ROCK_LEG)),
    ("ROCK_SOLID_B", guide(lit_outline(rock_rows(15, 8, lumps=2)), ROCK_LEG)),
    ("ROCK_SOLID_C", guide(lit_outline(rock_rows(15, 13, lumps=3)), ROCK_LEG)),
    *[(f"ROCK_EDGE_{m}_{v}", guide(lit_outline(rock_piece(m, i)), ROCK_LEG))
      for m in range(1, 15) for i, v in enumerate("AB")],
    *[(f"ROCK_NOTCH_{c}", guide(rock_notch(c), ROCK_LEG))
      for c in ("NE", "SE", "SW", "NW")],
    ("ROCK_RUBBLE",   guide(lit_outline(RUBBLE_STONES), ROCK_LEG)),
    ("ROCK_RUBBLE_B", guide(lit_outline(mirror(RUBBLE_STONES)), ROCK_LEG)),
    # THE FLATS: clay beds (ground overlays, three by tile hash), the dug pit
    # and the pit silting back.
    ("CLAY_BED_A",       guide(CLAY_BED_A, CLAY_LEG)),
    ("CLAY_BED_B",       guide(CLAY_BED_B, CLAY_LEG)),
    ("CLAY_BED_C",       guide(CLAY_BED_C, CLAY_LEG)),
    ("CLAY_PIT",         guide(CLAY_PIT, CLAY_LEG)),
    ("CLAY_PIT_SILTING", guide(CLAY_PIT_SILTING, CLAY_LEG)),
    # WORK (tools/peopleart.py): per WHO, 7 tools x 4 facings x 3 frames
    # (wind-up, strike, settle). Order is load-bearing, checked in write_ids:
    # SPR_<WHO>_AXE_D_A_TOP + tool*24 + dir*6 + frame*2 + half.
    *[cell for name, rows in peopleart.work_sprites()
      for cell in tall_people(name, rows)],
    # The seep and its spoiled state.
    ("SEEP",             guide(SEEP, SEEP_LEG)),
    ("SEEP_SPOILED",     guide(SEEP_SPOILED, SEEP_LEG)),
    # the seep's damp halo on its eight neighbours, N NE E SE S SW W NW.
    *[(f"SEEP_HALO_{d}", guide(SEEP_HALO[k], SEEP_LEG))
      for k, d in enumerate(("N", "NE", "E", "SE", "S", "SW", "W", "NW"))],
    *[(f"SEEP_SALT_{d}", guide(SEEP_SALT[k], SEEP_LEG))
      for k, d in enumerate(("N", "NE", "E", "SE", "S", "SW", "W", "NW"))],
    # POSES (tools/peopleart.py): per WHO, 6 poses x 4 facings x 2 frames;
    # then the sleepers and the dead, one cell each. Order is load-bearing,
    # checked in write_ids: SPR_<WHO>_SIT_D_A_TOP + pose*16 + dir*4 +
    # frame*2 + half; SPR_<WHO>_SLEEP_R_A + side*2 + frame.
    *[cell for name, rows in peopleart.pose_sprites()
      for cell in tall_people(name, rows)],
    *[(name, people(rows)) for name, rows in peopleart.cell_sprites()],
    # the rocky shore's ground, generated from references:
    # wrack, kelp, bare rock in reflected variants; gullies and pools by
    # which neighbours they join (tools/shoreart.py)
    *[(name, _shore(name, rows)) for name, rows in shoreart.sprites()],
    # the cliff foot and the cliff
    ("BOULDER_A",        guide(BOULDER_A, BOULDER_LEG)),
    ("BOULDER_B",        guide(BOULDER_B, BOULDER_LEG)),
    ("BOULDER_A_M",      derive("BOULDER_A", "fliph")),
    ("CLIFF_A",          guide(CLIFF_A, CLIFF_LEG)),
    ("CLIFF_B",          guide(CLIFF_B, CLIFF_LEG)),
    # OBJECTS AND PROPS (tools/propart.py), in the runs the
    # renderer indexes arithmetically (checked in write_ids): trees TOP[,
    # MID], BOT; reeds A..C two cells each; beds, samphire, the strandline
    # and the lone rocks by variant; the camp's 3x3 and its blueprint
    # ghosts; the hearth's and the loose fire's three frames; the wreckage
    # by kind (SIM_WRECK_* - 1).
    *[(name, _ground(name, rows)) for name, rows in propart.sprites()],
    *[(f"CAMP_BP_{p}", derive(f"CAMP_{p}", "blueprint"))
      for p in ("TENT_TL", "TENT_TR", "TENT_BL", "TENT_BR", "HEARTH_A", "LOGS",
                "WATTLE_L", "WATTLE_R")],
    ("POLE_BP_TOP",      derive("POLE_STAFF_TOP", "blueprint")),
    ("POLE_BP_BOT",      derive("POLE_STAFF_BOT", "blueprint")),
    # THE GROUND AND THE WATER (tools/groundart.py): the ground
    # families (FAM_<F>_*, FAM_STRIDE apart, checked in write_ids), the
    # water's surfaces, foam, wash, splash, the wader's ring, frost, snow and
    # the grass the seasons turn.
    *[(name, _ground(name, rows)) for name, rows in groundart.sprites()],
]


def quantise(freq):
    """Map {argb: count} onto the FROZEN MASTER. Returns (palette, mapping).

    Exact members map to themselves; near colours (within QUANT_MAX_D2) snap
    to the nearest member, printed so no snap is silent; anything farther
    fails the build demanding a visible table edit."""
    def dist(a, b):
        return (((a >> 16 & 0xFF) - (b >> 16 & 0xFF)) ** 2
                + ((a >> 8 & 0xFF) - (b >> 8 & 0xFF)) ** 2
                + ((a & 0xFF) - (b & 0xFF)) ** 2)
    mapping = {}
    legacy = MASTER[:LEGACY_N]
    for c in freq:
        if c in legacy:
            mapping[c] = disk_index(legacy.index(c))
            continue
        best = min(range(LEGACY_N), key=lambda i: dist(MASTER[i], c))
        d = dist(MASTER[best], c)
        if d > QUANT_MAX_D2:
            sys.exit(f"palette: {c & 0xFFFFFF:06X} (n={freq[c]}) is d2={d} "
                     f"from every master member -- a table decision, not a "
                     f"silent merge. Edit MASTER deliberately.")
        print(f"  snap {c & 0xFFFFFF:06X} (n={freq[c]}) -> "
              f"{MASTER[best] & 0xFFFFFF:06X}  d2={d}")
        mapping[c] = disk_index(best)
    return palette_on_disk(), mapping


def ink(px, k):
    """Kenney outlines a sprite in a dark shade of its own colour; the
    figures and rocks are outlined near-black. Recolour a picked sprite's
    silhouette edge (an opaque pixel with a transparent 4-neighbour inside
    the cell) to `k`, so camp pieces match. The cell border is not an edge:
    pieces of one object join there."""
    out = list(px)
    for y in range(TILE):
        for x in range(TILE):
            if px[y * TILE + x] == TRANSPARENT:
                continue
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                nx, ny = x + dx, y + dy
                if (0 <= nx < TILE and 0 <= ny < TILE
                        and px[ny * TILE + nx] == TRANSPARENT):
                    out[y * TILE + x] = k
                    break
    return out


def blueprint(px, pale, dark):
    """A construction ghost of a sprite: the silhouette's edge as a dashed
    blueprint-blue line, the inside left nearly empty. There is no blending, so the 'faded'
    look has to come from drawing less, not from alpha. Edge pixels are those
    with a transparent 4-neighbour (or the cell border); every other one along
    the edge is dropped by a checker so it reads as dashed. A sparse inner
    checker keeps large shapes from reading as hollow boxes."""
    out = [TRANSPARENT] * (TILE * TILE)
    for y in range(TILE):
        for x in range(TILE):
            if px[y * TILE + x] == TRANSPARENT:
                continue
            edge = False
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                nx, ny = x + dx, y + dy
                if not (0 <= nx < TILE and 0 <= ny < TILE):
                    continue    # the cell border is not an edge: pieces join
                if px[ny * TILE + nx] == TRANSPARENT:
                    edge = True
            if edge:
                if (x + y) % 3 != 2:
                    out[y * TILE + x] = pale
            elif (x % 4 == 0) and (y % 4 == 0):
                out[y * TILE + x] = dark
    return out


def build(packs_dir, out, proof_out=None, ids_out=None):
    sheets = {}
    # Kenney's sheets are read only while a pick still needs one; since the
    # menus were redrawn nothing does, so the build needs no packs.
    if any(src[0] == "pick" for _n, src in SPRITES):
        for key, rel in SHEETS.items():
            sheets[key] = png_read(f"{packs_dir}/{rel}")

    # Expand, and refuse a duplicate name before anything is numbered.
    seen = set()
    for name, _src in SPRITES:
        if name in seen:
            sys.exit(f"build: sprite name {name} appears twice")
        seen.add(name)

    # Pass 1: raw pixels of every pick, and the colour census for quantise().
    raw, freq = {}, {}
    for name, src in SPRITES:
        if src[0] != "pick":
            continue
        _k, skey, col, row, _xf = src
        w, h, rows = sheets[skey]
        x0, y0 = col * STRIDE, row * STRIDE
        if x0 + TILE > w or y0 + TILE > h:
            sys.exit(f"{name}: ({col},{row}) out of range for {skey}")
        strip = STRIP.get(name, ())
        cells = []
        for y in range(TILE):
            r = rows[y0 + y]
            for x in range(TILE):
                i = (x0 + x) * 4
                rgb = (r[i] << 16) | (r[i + 1] << 8) | r[i + 2]
                if r[i + 3] < 128 or rgb in strip:
                    cells.append(None)
                    continue
                argb = 0xFF000000 | rgb
                cells.append(argb)
                freq[argb] = freq.get(argb, 0) + 1
        raw[name] = cells

    palette, mapping = quantise(freq)

    def nearest(argb):
        def d(a, b):
            return (((a >> 16 & 0xFF) - (b >> 16 & 0xFF)) ** 2
                    + ((a >> 8 & 0xFF) - (b >> 8 & 0xFF)) ** 2
                    + ((a & 0xFF) - (b & 0xFF)) ** 2)
        # Skips the transparent slot: it holds 0 on disk and a dark generated
        # colour would otherwise snap onto it and draw as nothing.
        return min((disk_index(i) for i in range(LEGACY_N)),
                   key=lambda i: d(palette[i], argb))

    def exact(argb):
        if argb not in MASTER:
            sys.exit(f"{argb & 0xFFFFFF:06X} is not a master member")
        return disk_index(MASTER.index(argb))

    # Pass 2: every sprite's indexed pixels, in list order.
    tiles, by_name = [], {}
    for name, src in SPRITES:
        kind = src[0]
        if kind == "pick":
            px = [TRANSPARENT if c is None else mapping[c] for c in raw[name]]
            if src[4] == "ink":
                px = ink(px, nearest(0xFF2A2E38))
            elif src[4]:
                px = grid_px(px, src[4])
        elif kind == "gen":
            px = []
            for line in src[1]:
                for ch in line:
                    if ch == ".":
                        px.append(TRANSPARENT)
                    elif ch not in GEN_COLOURS:
                        sys.exit(f"{name}: no GEN_COLOURS letter {ch!r}")
                    else:
                        px.append(nearest(GEN_COLOURS[ch]))
        elif kind == "people":
            px = [TRANSPARENT if ch == "." else exact(peopleart.argb(ch))
                  for line in src[1] for ch in line]
        elif kind == "guide":
            px = [TRANSPARENT if ch == "." else
                  exact(0xFF000000 | peopleart.PALETTE[src[2][ch]])
                  for line in src[1] for ch in line]
        elif kind == "derive":
            base = by_name.get(src[1])
            if base is None:
                sys.exit(f"{name}: derives from {src[1]}, which is not an "
                         f"EARLIER entry")
            fx = src[2]
            if fx == "blueprint":
                px = blueprint(base, nearest(0xFF63C5CF), nearest(0xFFF7F7F7))
            else:
                px = grid_px(base, fx)
        else:
            sys.exit(f"{name}: unknown source kind {kind}")
        # THE 16-COLOUR PER-SPRITE BOUND (the house convention), enforced here
        # rather than remembered.
        ncol = len(set(px) - {TRANSPARENT})
        if ncol > 16:
            sys.exit(f"{name}: {ncol} colours; the per-sprite bound is 16")
        by_name[name] = px
        tiles.append((name, bytes(px)))

    if len(tiles) > 2048:
        sys.exit(f"build: {len(tiles)} sprites; tiles.c holds SPR_MAX 2048")

    with open(out, "wb") as f:
        # PAL_MAX AND NOT len(palette): the block is PAL_MAX entries padded
        # with zero, and a reader needs the block size to find pixel data.
        # Zero in this field means 32, for atlases written before it existed.
        f.write(b"TW16" + struct.pack("<HH", len(tiles), PAL_MAX))
        for i in range(PAL_MAX):
            f.write(struct.pack("<I", palette[i] if i < len(palette) else 0))
        for _name, px in tiles:
            f.write(px)
    print(f"build: {out}: {len(tiles)} tiles, "
          f"{len(MASTER)} colours in {PAL_MAX} slots "
          f"(index {TRANSPARENT} is the transparent hole)")
    use = {}
    for _name, px in tiles:
        for v in px:
            if v != TRANSPARENT:
                use[v] = use.get(v, 0) + 1
    print("  census (index colour pixels):")
    for i in range(len(palette)):
        print(f"   [{i:2}] {palette[i] & 0xFFFFFF:06X} {use.get(i, 0):5}")
    for i, (name, _px) in enumerate(tiles):
        print(f"  [{i:3}] {name}")
    if proof_out:
        proof(tiles, palette, proof_out)
    if ids_out:
        write_ids(tiles, ids_out)


def proof(tiles, palette, out):
    """4x contact sheet of the whole atlas, 16 per row in index order, so the
    sprite at row r, column c is index r*16+c."""
    z, gap, per = 4, 4, 16
    n = len(tiles)
    nrows = (n + per - 1) // per
    cw = TILE * z + gap
    w = per * cw + gap
    h = nrows * cw + gap
    rows = [bytearray(b"\x20\x20\x20\xFF" * w) for _ in range(h)]
    for ti, (_name, px) in enumerate(tiles):
        ox = gap + (ti % per) * cw
        oy = gap + (ti // per) * cw
        for y in range(TILE * z):
            line = rows[oy + y]
            for x in range(TILE * z):
                v = px[(y // z) * TILE + (x // z)]
                if v == TRANSPARENT:
                    continue
                c = palette[v]
                i = (ox + x) * 4
                line[i:i + 4] = bytes(((c >> 16) & 0xFF, (c >> 8) & 0xFF,
                                       c & 0xFF, 0xFF))
    png_write(out, w, h, [bytes(r) for r in rows])
    print(f"proof: {out}")


IDS_HEAD = """\
/* GENERATED by tools/pack2bin.py from its SPRITES list -- do not edit.
 * Rebuild with:
 *   python3 tools/pack2bin.py build assets/packs -o assets/sprites16.bin
 *
 * A sprite's index is its position in SPRITES, so these names and
 * assets/sprites16.bin cannot disagree as long as both come from one build.
 *
 * NAMING
 *   Figures are 16x32, two cells: <NAME>_TOP is drawn one cell above
 *   <NAME>_BOT, and _BOT sits on the figure's own tile.
 *   PEOPLE (tools/peopleart.py), WHO = STAFF or COLONIST; strangers wear
 *   the colonist's art. The leader is a colonist with the STAFF sheet drawn
 *   over them (behind, facing R); STAFF has no body cell. Per WHO, laid out so arithmetic works (checked at
 *   build time), dir 0..3 = D U L R throughout:
 *     walk   SPR_<WHO>_D_STAND_TOP + dir * 10 + frame * 2 + half
 *            frame 0 STAND, 1..4 WALK_1..4 (contact, passing, contact,
 *            passing)
 *     work   SPR_<WHO>_AXE_D_A_TOP + tool * 24 + dir * 6 + frame * 2 + half
 *            tool 0..6 = AXE PICK MALLET SPADE SICKLE RAKE HANDS, frame 0 A
 *            wind-up, 1 B strike, 2 C settle; the tool is part of the figure
 *     poses  SPR_<WHO>_SIT_D_A_TOP + pose * 16 + dir * 4 + frame * 2 + half
 *            pose 0..5 = SIT EAT DRINK SHIFT LOOK BREATHE
 *     sleep  SPR_<WHO>_SLEEP_R_A + side * 2 + frame, one cell, side 0 = head
 *            right, 1 = head left
 *     body   SPR_<WHO>_BODY_R / _L, one cell: the dead
 *   Colonists draw through the look remap: LOOK_SLOT_IDX (skin, hair, shirt,
 *   trousers) maps to row v of LOOK_TABLE, all palette members. STAFF is
 *   drawn without it.
 *   NEED_* are the leader's need icons (hunger, warmth, rest), centred in
 *   the cell. CAMP_HEARTH_A..C are the fire's three frames, CAMP_HEARTH_COLD
 *   the hearth out of fuel. WRECK_* are the wreckage by kind, in
 *   SIM_WRECK_* order from NAME_TAG.
 *
 *   Overhead icons (ZZZ, SHOUT) sit low in their cell: draw them in the
 *   cell above a figure's _TOP cell. A CARRY_* load stands on its cell's
 *   bottom row: draw it down on the head (draw_world.c's LOAD_DOWN).
 *   EDGE_ARROW_<DIR> points toward <DIR>. TIDE_GAUGE_<n>: n = 0..7 is the
 *   tide phase in eighths, 0 = low water, 2 = rising mid, 4 = high water,
 *   6 = falling mid; the needle turns clockwise from the bottom.
 *   CAMP_* pieces form a 3x3 camp (tools/propart.py): TENT_TL TENT_TR LOGS /
 *   TENT_BL TENT_BR HEARTH / WATTLE_L (gate) WATTLE_R. CAMP_BP_* are the
 *   same pieces as a blueprint ghost.
 */
#ifndef TW_RENDER_SPRITE_IDS_H
#define TW_RENDER_SPRITE_IDS_H

"""


def _check_layout(idx, base, names, strides, what):
    """names: the nested name parts; strides: the index step for each."""
    import itertools
    for combo in itertools.product(*[list(enumerate(n)) for n in names]):
        n = "_".join(p for _i, p in combo)
        want = idx[base] + sum(i * st for (i, _p), st in zip(combo, strides))
        if idx.get(n) != want:
            sys.exit(f"ids: {n} is at {idx.get(n)}, the {what} layout rule "
                     f"says {want}")


def _c_table(name, rows, fmt="{}"):
    out = [f"#define {name} {{ \\\n"]
    for r in rows:
        out.append("    { " + ", ".join(fmt.format(v) for v in r) + " }, \\\n")
    out.append("}\n")
    return out


def ground_ids(idx, width):
    """The ground families' layout and the four lookups
    (tools/groundart.py builds them from the palette's names)."""
    g = groundart
    lines = ["\n/* Ground families (tools/groundart.py), FAM_STRIDE\n"
             " * apart from SPR_FAM_SEA_B0 in rank order: B0..B3, then the\n"
             " * corner cuts T<R S><NE SE SW NW><a><b> (round or a slant; a, b:\n"
             " * where it meets the quadrant's two sides), the edge bulges E<dir><half><v>\n"
             " * (dir N E S W), the damp fringe D<dir>. */\n"]
    base = idx["FAM_SEA_B0"]
    for f, fam in enumerate(g.FAMILIES):
        want = base + f * g.FAM_STRIDE
        names = ([f"FAM_{fam}_B{v}" for v in range(g.N_BASE)]
                 + [f"FAM_{fam}_T{g.cut_name(c)}" for c in g.CUTS]
                 + [f"FAM_{fam}_E{d}{h}{v}" for d in g.DIRS
                    for h in range(2) for v in range(2)]
                 + [f"FAM_{fam}_D{d}" for d in g.DIRS])
        for k, n in enumerate(names):
            if idx.get(n) != want + k:
                sys.exit(f"ids: {n} is at {idx.get(n)}, the family layout "
                         f"says {want + k}")
        lines.append(f"#define {('FAM_' + fam).ljust(width)} {f}\n")
    lines.append(f"#define {'FAM_COUNT'.ljust(width)} {len(g.FAMILIES)}\n")
    lines.append(f"#define {'FAM_STRIDE'.ljust(width)} {g.FAM_STRIDE}\n")
    lines.append(f"#define {'FAM_BASES'.ljust(width)} {g.N_BASE}\n")
    lines.append(f"#define {'FAM_TRI'.ljust(width)} {g.N_BASE}\n")
    lines.append(f"#define {'FAM_EDGE'.ljust(width)} {g.N_BASE + g.N_TRI}\n")
    lines.append(f"#define {'FAM_FRINGE'.ljust(width)} {g.N_BASE + g.N_TRI + 16}\n")
    lines.append(f"#define {'SNOW_VARIANTS'.ljust(width)} {g.SNOW_N}\n")
    # runs draw_world.c indexes arithmetically: each must be consecutive
    for run in ([f"FOAM_E{d}{h}{v}{f}" for d in g.DIRS for h in "01"
                 for v in "01" for f in "01"],
                [f"FOAM_{s}{g.cut_name(c)}{f}" for s in "TI" for c in g.CUTS
                 for f in "01"],
                [f"WASH_E{d}{h}{v}_{f}" for d in g.DIRS for h in "01"
                 for v in "01" for f in "ABC"],
                [f"WASH_T{g.cut_name(c)}_{f}" for c in g.CUTS for f in "ABC"],
                [f"BED_{look}{f}" for look in "AB" for f in "AB"],
                ["GLINT_A", "GLINT_B"], ["SHEEN_A", "SHEEN_B"],
                ["SPLASH_A", "SPLASH_B", "SPLASH_C"],
                ["WADE_BACK_A", "WADE_BACK_B"], ["WADE_FRONT_A", "WADE_FRONT_B"],
                ["FROST_A", "FROST_B", "FROST_C", "FROST_D"],
                [f"SNOW_{f}" for f in "ABCDEFGH"[:g.SNOW_N]],
                ["TURF_A", "TURF_B", "TURF_C"], ["TUFT_A", "TUFT_B", "TUFT_C"]):
        for k, n in enumerate(run):
            if idx.get(n) != idx[run[0]] + k:
                sys.exit(f"ids: {n} is not {k} after {run[0]}")

    pal = palette_on_disk()
    guide_by_rgb = {0xFF000000 | v: n for n, v in peopleart.PALETTE.items()}

    def didx(name):
        return disk_index(MASTER.index(0xFF000000 | peopleart.PALETTE[name]))
    slots = range(PAL_MAX)
    wet, damp, night = [], [], []
    for lv in range(1, 7):
        wet.append([0 if s == TRANSPARENT else
                    didx(g.wet_index(pal[s] & 0xFFFFFF, lv)) for s in slots])
        # 255: a legacy colour, darkened by tiles.c's old rule
        damp.append([didx(g.damp_name(guide_by_rgb[pal[s]], lv))
                     if s != TRANSPARENT and pal[s] in guide_by_rgb
                     and MASTER.index(pal[s]) >= LEGACY_N else 255
                     for s in slots])
    for lv in range(1, 5):
        row = []
        for s in slots:
            if s != TRANSPARENT and pal[s] in guide_by_rgb and \
                    MASTER.index(pal[s]) >= LEGACY_N:
                r, gg, b = g.night_rgb(guide_by_rgb[pal[s]], lv)
                row.append(0xFF000000 | (r << 16) | (gg << 8) | b)
            else:
                row.append(0)     # 0: a legacy colour, tiles.c's night_shade
        night.append(row)
    plant = []
    for kind in g.PLANT_KINDS:
        row = []
        for s in slots:
            t = None
            if s != TRANSPARENT:
                nm = guide_by_rgb.get(pal[s]) if MASTER.index(pal[s]) >= LEGACY_N else None
                t = g.plant_target(kind, pal[s] & 0xFFFFFF, nm)
            row.append(didx(t) if t else s)
        plant.append(row)
    lines.append("\n/* The ramps, per palette slot (PAL_SLOTS): WET_IDX[level-1] and\n"
                 " * DAMP_IDX[level-1] are the slot a colour becomes (255 in DAMP:\n"
                 " * a legacy colour, darkened the old way); NIGHT_RGB[level-1] is\n"
                 " * its night colour (0: legacy, tiles.c's night_shade);\n"
                 " * PLANT_REMAP[kind] turns the greens with the season. */\n")
    lines.append(f"#define {'PAL_SLOTS'.ljust(width)} {PAL_MAX}\n")
    for k, kind in enumerate(g.PLANT_KINDS):
        lines.append(f"#define {('PLANT_' + kind).ljust(width)} {k}\n")
    lines.append(f"#define {'PLANT_KINDS'.ljust(width)} {len(g.PLANT_KINDS)}\n")
    lines += _c_table("WET_IDX", wet)
    lines += _c_table("DAMP_IDX", damp)
    lines += _c_table("NIGHT_RGB", night, "0x{:08X}u")
    lines += _c_table("PLANT_REMAP", plant)
    return lines


def write_ids(tiles, out):
    names = [n for n, _ in tiles]
    idx = {n: i for i, n in enumerate(names)}
    halves = ("TOP", "BOT")
    walk = ("STAND",) + tuple(f"WALK_{k}" for k in range(1, 5))
    for who in ("STAFF", "COLONIST"):
        _check_layout(idx, f"{who}_D_STAND_TOP",
                      [(who,), "DULR", walk, halves], [0, 10, 2, 1], "walk")
        _check_layout(idx, f"{who}_AXE_D_A_TOP",
                      [(who,), peopleart.WORK_TOOLS, "DULR", "ABC", halves],
                      [0, 24, 6, 2, 1], "work")
        _check_layout(idx, f"{who}_SIT_D_A_TOP",
                      [(who,), peopleart.POSE_KINDS, "DULR", "AB", halves],
                      [0, 16, 4, 2, 1], "pose")
        _check_layout(idx, f"{who}_SLEEP_R_A",
                      [(who,), ("SLEEP",), "RL", "AB"], [0, 0, 2, 1], "sleep")
    # a frame's staff is the colonist's frame less one sheet (draw_world.c)
    for n, sheet in (("D_STAND_TOP", 40), ("AXE_D_A_TOP", 168),
                     ("SIT_D_A_TOP", 96), ("SLEEP_R_A", 4)):
        if idx["COLONIST_" + n] - idx["STAFF_" + n] != sheet:
            sys.exit(f"ids: STAFF_{n} is not one sheet before COLONIST_{n}")
    # propart runs (tools/propart.py): runs draw_world.c indexes by offset
    for run in (["TREE_PINE_TOP", "TREE_PINE_MID", "TREE_PINE_BOT"],
                ["TREE_SPIRE_TOP", "TREE_SPIRE_MID", "TREE_SPIRE_BOT"],
                ["TREE_BROAD_TOP", "TREE_BROAD_MID", "TREE_BROAD_BOT"],
                ["TREE_SCRUB_TOP", "TREE_SCRUB_BOT"],
                [f"REEDS_{v}_{h}" for v in "ABC" for h in halves],
                ["COCKLE_BED_A", "COCKLE_BED_B"], ["SAMPHIRE_A", "SAMPHIRE_B"],
                ["STRAND_A", "STRAND_B", "STRAND_C"], ["ROCK_A", "ROCK_B", "ROCK_C"],
                ["CAMP_HEARTH_A", "CAMP_HEARTH_B", "CAMP_HEARTH_C"],
                ["FIRE_LOOSE_A", "FIRE_LOOSE_B", "FIRE_LOOSE_C"],
                ["WRECK_TAG", "WRECK_SHOE", "WRECK_CRATE", "WRECK_BODY", "WRECK_POST"],
                ["POLE_STAFF_TOP", "POLE_STAFF_BOT"], ["POLE_BP_TOP", "POLE_BP_BOT"],
                ["NEED_HUNGER", "NEED_WARMTH", "NEED_REST"]):
        for k, n in enumerate(run):
            if idx.get(n) != idx[run[0]] + k:
                sys.exit(f"ids: {n} is not {k} after {run[0]}")
    width = max(len(n) for n in names) + 4
    lines = [IDS_HEAD]
    for i, n in enumerate(names):
        lines.append(f"#define {('SPR_' + n).ljust(width)} {i}\n")
    lines.append(f"\n#define {'SPR_COUNT'.ljust(width)} {len(names)}\n")
    # The guide's colours by disk index, and the colonist look table built
    # from them (peopleart.LOOKS): tiles.c remaps LOOK_SLOT_IDX[k] to row v's
    # k-th entry for look variant v.
    def pal(name):
        return disk_index(MASTER.index(0xFF000000 | peopleart.PALETTE[name]))
    lines.append("\n/* The style guide's palette, by disk index. */\n")
    for name in peopleart.PALETTE:
        lines.append(f"#define {('PAL_' + name.upper()).ljust(width)} {pal(name)}\n")
    lines.append(f"\n#define {'LOOK_SLOTS'.ljust(width)} {len(peopleart.LOOK_SLOTS)}\n")
    lines.append(f"#define {'LOOK_ROWS'.ljust(width)} {len(peopleart.LOOKS)}\n")
    lines.append("#define LOOK_SLOT_IDX { "
                 + ", ".join(str(pal(n)) for n in peopleart.LOOK_SLOTS) + " }\n")
    lines.append("#define LOOK_TABLE { \\\n")
    for row in peopleart.LOOKS:
        lines.append("    { " + ", ".join(str(pal(n)) for n in row) + " }, \\\n")
    lines.append("}\n")
    lines += ground_ids(idx, width)
    # The screens' colours (tools/uiart.py), every one a palette member.
    lines.append("\n/* The screens' colours, named palette members (tools/uiart.py). */\n")
    for name, argb, pname in uiart.ui_defines():
        lines.append(f"#define {('UI_' + name).ljust(width)} 0x{argb:08X}u  /* {pname} */\n")
    lines.append("\n#endif /* TW_RENDER_SPRITE_IDS_H */\n")
    with open(out, "w") as f:
        f.write("".join(lines))
    print(f"ids: {out} ({len(names)} names)")


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("peek")
    p.add_argument("sheet")
    p.add_argument("out")
    b = sub.add_parser("build")
    b.add_argument("packs_dir")
    b.add_argument("-o", "--out", required=True)
    b.add_argument("--proof")
    b.add_argument("--ids", default=os.path.join(
        here, "..", "src", "render", "sprite_ids.h"),
        help="generated C header (default src/render/sprite_ids.h)")
    a = ap.parse_args()
    if a.cmd == "peek":
        peek(a.sheet, a.out)
    else:
        build(a.packs_dir, a.out, a.proof, a.ids)


if __name__ == "__main__":
    main()
